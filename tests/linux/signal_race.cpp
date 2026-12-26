#include <coro/coro.hpp>
#include <coro/executors/serial_executor.hpp>
#include <coro/sync/channel.hpp>
#include <coro/sync/latch.hpp>
#include <coro/sync/mutex.hpp>
#include <coro/sync/pipe.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

using namespace std::chrono_literals;

/// Runs `onExternal` on another thread at the start of external(), and gives it the time to signal the event which the
/// coroutine is about to wait for.
class SignaledInExternal : public coro::SerialExecutor {
public:
    explicit SignaledInExternal(std::function<void()> onExternal)
        : coro::SerialExecutor(Tag {})
        , _onExternal(std::move(onExternal)) {}

    ~SignaledInExternal() {
        _signal.join();
    }

protected:
    void external(coro::CoroHandle coro) override {
        signal();
        coro::SerialExecutor::external(std::move(coro));
    }

private:
    void signal() {
        _signal = std::thread(_onExternal);
        std::this_thread::sleep_for(100ms);
    }

    std::function<void()> _onExternal;
    std::thread _signal;
};

/// Its schedule() returns long after the coroutine has been queued, and records whether the executor has been destroyed
/// by then.
class SlowToSchedule : public coro::SerialExecutor {
public:
    explicit SlowToSchedule(std::shared_ptr<std::atomic<bool>> destroyedWhileScheduling)
        : coro::SerialExecutor(Tag {})
        , _destroyedWhileScheduling(std::move(destroyedWhileScheduling)) {}

    ~SlowToSchedule() {
        if (*_scheduling > 0) {
            *_destroyedWhileScheduling = true;
        }
    }

protected:
    void schedule(coro::CoroHandle coro) override {
        const auto scheduling = _scheduling;
        ++*scheduling;
        coro::SerialExecutor::schedule(std::move(coro));
        std::this_thread::sleep_for(100ms);
        --*scheduling;
    }

private:
    std::shared_ptr<std::atomic<bool>> _destroyedWhileScheduling;
    std::shared_ptr<std::atomic<int>> _scheduling = std::make_shared<std::atomic<int>>(0);
};

coro::Task<void> waitFor(coro::Latch latch) {
    co_await latch;
}

coro::Task<void> lockOnce(coro::Mutex& mutex) {
    auto lock = co_await mutex;
}

coro::Task<void> lockUntil(coro::Mutex& mutex, coro::Latch locked, coro::Latch release) {
    auto lock = co_await mutex;
    locked.count_down();
    co_await release;
}

coro::Task<void> readOnce(coro::Pipe<int>& pipe) {
    co_await pipe.read();
}

coro::Task<void> receiveOnce(coro::Channel<int> channel) {
    co_await channel.receive();
}

/// An executor which still waits for an event which has already come keeps the coroutine, which keeps the executor.
template <typename MakeTask>
void expectReleasedAfter(MakeTask makeTask, std::function<void()> signal) {
    std::weak_ptr<coro::Executor> released;
    {
        auto executor = std::make_shared<SignaledInExternal>(std::move(signal));
        released = executor;
        executor->syncWait(makeTask());
    }
    for (int i = 0; i < 100 && !released.expired(); ++i) {
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_TRUE(released.expired());
}

TEST(SignalRace, LatchSignaledWhileTheWaitIsRegistered) {
    coro::Latch latch {1};
    expectReleasedAfter([&] { return waitFor(latch); }, [latch]() mutable { latch.count_down(); });
}

TEST(SignalRace, MutexUnlockedWhileTheWaitIsRegistered) {
    coro::Mutex mutex;
    coro::Latch locked {1};
    coro::Latch release {1};
    auto holder = coro::SerialExecutor::create();
    auto held = holder->future(lockUntil(mutex, locked, release));
    holder->syncWait(waitFor(locked));
    expectReleasedAfter([&] { return lockOnce(mutex); }, [release]() mutable { release.count_down(); });
    held.get();
}

/// The coroutine holds the last reference to its executor, so it is destroyed once the coroutine finishes.
void expectOutlivesSchedule(coro::Task<void> task, std::function<void()> signal) {
    auto destroyedWhileScheduling = std::make_shared<std::atomic<bool>>(false);
    auto finished = std::make_shared<SlowToSchedule>(destroyedWhileScheduling)->future(std::move(task));
    std::this_thread::sleep_for(50ms);
    signal();
    finished.get();
    EXPECT_FALSE(*destroyedWhileScheduling);
}

TEST(SignalRace, ExecutorOutlivesTheScheduleOfALatch) {
    coro::Latch latch {1};
    expectOutlivesSchedule(waitFor(latch), [&] { latch.count_down(); });
}

TEST(SignalRace, ExecutorOutlivesTheScheduleOfAPipe) {
    coro::Pipe<int> pipe;
    expectOutlivesSchedule(readOnce(pipe), [&] { pipe.write(1); });
}

TEST(SignalRace, ExecutorOutlivesTheScheduleOfAMutex) {
    coro::Mutex mutex;
    coro::Latch locked {1};
    coro::Latch release {1};
    auto holder = coro::SerialExecutor::create();
    auto held = holder->future(lockUntil(mutex, locked, release));
    holder->syncWait(waitFor(locked));
    expectOutlivesSchedule(lockOnce(mutex), [&] {
        release.count_down();
        held.get();
    });
}

TEST(SignalRace, ExecutorOutlivesTheScheduleOfAChannel) {
    coro::Channel<int> channel;
    expectOutlivesSchedule(receiveOnce(channel), [&] { channel.send(1); });
}
