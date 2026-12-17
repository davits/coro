#include <coro/coro.hpp>
#include <coro/executors/serial_executor.hpp>
#include <coro/sleep.hpp>
#include <coro/sync/channel.hpp>
#include <coro/sync/latch.hpp>
#include <coro/sync/mutex.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;

/// Counts how many times the coroutine it watches is scheduled to be resumed.
class WakeCounter : public coro::SerialExecutor {
public:
    using Ref = std::shared_ptr<WakeCounter>;

    static Ref create() {
        return std::make_shared<WakeCounter>(Tag {});
    }

    WakeCounter(Tag)
        : coro::SerialExecutor(Tag {}) {}

    /// Counts the wakes of the coroutine whose promise this is, from now on.
    void watch(const coro::PromiseBase& promise) {
        _watched = &promise;
    }

    int wakes() const {
        return _wakes;
    }

protected:
    void schedule(coro::CoroHandle coro) override {
        if (&coro.promise() == _watched.load()) {
            ++_wakes;
        }
        coro::SerialExecutor::schedule(std::move(coro));
    }

private:
    std::atomic<const coro::PromiseBase*> _watched = nullptr;
    std::atomic<int> _wakes = 0;
};

coro::Task<void> waitForLatch(WakeCounter* executor, coro::Latch latch) {
    executor->watch(co_await coro::currentPromise);
    co_await latch;
}

coro::Task<void> stopThenSignal(coro::StopSource source, coro::Latch latch) {
    source.requestStop();
    latch.count_down();
    co_return;
}

} // namespace

TEST(Wake, CallbackRunsOnceWhenInvokedConcurrently) {
    for (int round = 0; round < 200; ++round) {
        std::atomic<int> runs = 0;
        std::atomic<bool> go = false;
        auto callback = coro::Callback::create([&runs] { ++runs; });
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&] {
                while (!go) {
                }
                callback->invoke();
            });
        }
        go = true;
        for (auto& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(runs, 1);
    }
}

// Each test below stops a waiting coroutine and fires the event it waits for, both on the executor's thread, so the
// coroutine can not run in between: both happen before it is resumed.

TEST(Wake, LatchStoppedAndSignaledWakesOnce) {
    auto executor = WakeCounter::create();
    coro::StopSource source;
    coro::Latch latch {1};
    auto waiting = executor->future(waitForLatch(executor.get(), latch).setStopToken(source.token()));
    executor->syncWait(stopThenSignal(source, latch));
    EXPECT_THROW(waiting.get(), coro::StopError);
    EXPECT_EQ(executor->wakes(), 1);
}

namespace {

coro::Task<void> holdMutex(coro::Mutex& mutex, coro::Latch waiterQueued, coro::StopSource source) {
    auto lock = co_await mutex;
    co_await waiterQueued;
    // the stop wakes the waiter, then the unlock hands the mutex over to it
    source.requestStop();
    lock.reset();
}

coro::Task<void> lockMutex(WakeCounter* executor, coro::Mutex& mutex, coro::Latch waiterQueued) {
    executor->watch(co_await coro::currentPromise);
    // the holder resumes only once this coroutine has suspended on the mutex below
    waiterQueued.count_down();
    auto lock = co_await mutex;
}

} // namespace

TEST(Wake, MutexStoppedAndHandedOverWakesOnce) {
    auto executor = WakeCounter::create();
    coro::StopSource source;
    coro::Mutex mutex;
    coro::Latch waiterQueued {1};
    auto holding = executor->future(holdMutex(mutex, waiterQueued, source));
    auto waiting = executor->future(lockMutex(executor.get(), mutex, waiterQueued).setStopToken(source.token()));
    holding.get();
    // the lock was handed over, and the stopped waiter released it
    EXPECT_THROW(waiting.get(), coro::StopError);
    EXPECT_EQ(executor->wakes(), 1);
}

namespace {

coro::Task<std::optional<int>> receive(WakeCounter* executor, coro::Channel<int> channel) {
    executor->watch(co_await coro::currentPromise);
    co_return co_await channel.receive();
}

coro::Task<bool> sendWhenReceived(WakeCounter* executor, coro::BoundedChannel<int> channel) {
    executor->watch(co_await coro::currentPromise);
    co_return co_await channel.send(7);
}

} // namespace

TEST(Wake, ChannelReceiveStoppedAndSentToWakesOnce) {
    auto executor = WakeCounter::create();
    coro::StopSource source;
    coro::Channel<int> channel;
    auto waiting = executor->future(receive(executor.get(), channel).setStopToken(source.token()));
    executor->syncWait([](coro::StopSource source, coro::Channel<int> channel) -> coro::Task<void> {
        source.requestStop();
        channel.send(7);
        co_return;
    }(source, channel));
    // the value was handed over before the receiver ran, so it is not lost
    EXPECT_EQ(waiting.get(), 7);
    EXPECT_EQ(executor->wakes(), 1);
}

TEST(Wake, ChannelSendStoppedAndReceivedWakesOnce) {
    auto executor = WakeCounter::create();
    coro::StopSource source;
    coro::BoundedChannel<int> channel {0};
    auto waiting = executor->future(sendWhenReceived(executor.get(), channel).setStopToken(source.token()));
    auto received = executor->syncWait(
        [](coro::StopSource source, coro::BoundedChannel<int> channel) -> coro::Task<std::optional<int>> {
            source.requestStop();
            co_return co_await channel.receive();
        }(source, channel));
    EXPECT_EQ(received, 7);
    EXPECT_TRUE(waiting.get());
    EXPECT_EQ(executor->wakes(), 1);
}

namespace {

coro::Task<void> sleepFor(WakeCounter* executor, uint32_t ms) {
    executor->watch(co_await coro::currentPromise);
    co_await coro::sleep(ms);
}

} // namespace

TEST(Wake, SleepStoppedAndTimedOutWakesOnce) {
    auto executor = WakeCounter::create();
    coro::StopSource source;
    auto waiting = executor->future(sleepFor(executor.get(), 20).setStopToken(source.token()));
    executor->syncWait([](coro::StopSource source) -> coro::Task<void> {
        source.requestStop();
        // the timer fires while the stopped sleeper waits for this to return
        std::this_thread::sleep_for(100ms);
        co_return;
    }(source));
    EXPECT_THROW(waiting.get(), coro::StopError);
    EXPECT_EQ(executor->wakes(), 1);
}

namespace {

coro::Task<int> valueWhenSignaled(coro::Latch latch) {
    co_await latch;
    co_return 1;
}

coro::Task<int> awaitTask(WakeCounter* executor, coro::Task<int> task) {
    executor->watch(co_await coro::currentPromise);
    co_return co_await std::move(task);
}

} // namespace

TEST(Wake, TaskOnAnotherExecutorStoppedAndFinishedWakesOnce) {
    auto executor = WakeCounter::create();
    auto other = coro::SerialExecutor::create();
    coro::StopSource source;
    coro::Latch latch {1};
    auto task = other->schedule(valueWhenSignaled(latch));
    auto waiting = executor->future(awaitTask(executor.get(), task).setStopToken(source.token()));
    executor->syncWait(
        [](coro::StopSource source, coro::Latch latch, coro::SerialExecutor::Ref other) -> coro::Task<void> {
            source.requestStop();
            latch.count_down();
            // the task finishes on the other executor while the stopped awaiter waits for this to return
            other->drain();
            co_return;
        }(source, latch, other));
    EXPECT_THROW((void)waiting.get(), coro::StopError);
    EXPECT_EQ(executor->wakes(), 1);
}

namespace {

coro::Task<void> setWhenSignaled(coro::Latch latch, bool& done) {
    co_await latch;
    done = true;
}

coro::Task<void> catchStopThenWait(coro::Latch first, coro::Latch second, bool& childDone, bool& resumedEarly) {
    try {
        co_await first;
    } catch (const coro::StopError&) {
    }
    // a wait which the stop does not end: a child with a stop token of its own, on the same executor
    try {
        co_await setWhenSignaled(second, childDone).setStopToken({});
    } catch (const coro::StopError&) {
    }
    resumedEarly = !childDone;
}

coro::Task<void> countDown(coro::Latch latch) {
    latch.count_down();
    co_return;
}

} // namespace

TEST(Wake, StoppedCoroutineWaitingAgainIsNotResumedEarly) {
    auto executor = coro::SerialExecutor::create();
    coro::StopSource source;
    coro::Latch first {1};
    coro::Latch second {1};
    bool childDone = false;
    bool resumedEarly = false;
    auto waiting =
        executor->future(catchStopThenWait(first, second, childDone, resumedEarly).setStopToken(source.token()));
    executor->syncWait([](coro::StopSource source, coro::Latch first, coro::Latch second) -> coro::Task<void> {
        source.requestStop();
        first.count_down();
        // scheduled behind the waiter, which by then has gone on to wait for its child
        const auto& executor = co_await coro::currentExecutor;
        executor->schedule(countDown(second));
    }(source, first, second));
    waiting.get();
    EXPECT_FALSE(resumedEarly);
    executor->drain();
}
