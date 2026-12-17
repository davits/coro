#include <coro/coro.hpp>
#include <coro/executors/serial_executor.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>

namespace {

coro::Task<int> work(std::atomic<bool>& started) {
    started = true;
    co_return 42;
}

coro::Task<int> counted(std::atomic<int>& runs) {
    ++runs;
    co_return 42;
}

coro::Task<int> failing() {
    throw std::runtime_error("failed");
    co_return 0;
}

coro::Task<void> voidWork(std::atomic<bool>& started) {
    started = true;
    co_return;
}

template <typename R>
coro::Task<R> awaitIt(coro::TaskOrValue<R> taskOrValue) {
    co_return co_await std::move(taskOrValue);
}

coro::Task<void> awaitVoid(coro::TaskOrValue<void> taskOrValue) {
    co_await std::move(taskOrValue);
}

static_assert(std::is_copy_constructible_v<coro::TaskOrValue<int>>);
static_assert(std::is_copy_assignable_v<coro::TaskOrValue<int>>);
static_assert(std::is_copy_constructible_v<coro::TaskOrValue<void>>);
static_assert(std::is_copy_assignable_v<coro::TaskOrValue<void>>);
static_assert(!std::is_copy_constructible_v<coro::TaskOrValue<std::unique_ptr<int>>>);
static_assert(std::is_move_constructible_v<coro::TaskOrValue<std::unique_ptr<int>>>);

} // namespace

TEST(TaskOrValue, ScheduledTaskRunsBeforeItIsAwaited) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    auto scheduled = executor->schedule(coro::TaskOrValue<int> {work(started)});
    EXPECT_TRUE(scheduled.isTask());
    executor->drain();
    EXPECT_TRUE(started);
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(scheduled))), 42);
}

TEST(TaskOrValue, NextRunsTheTask) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    auto scheduled = executor->next(coro::TaskOrValue<int> {work(started)});
    executor->drain();
    EXPECT_TRUE(started);
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(scheduled))), 42);
}

TEST(TaskOrValue, ValuePassesThrough) {
    auto executor = coro::SerialExecutor::create();
    auto scheduled = executor->schedule(coro::TaskOrValue<int> {7});
    EXPECT_TRUE(scheduled.isValue());
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(scheduled))), 7);
}

TEST(TaskOrValue, ExceptionReachesTheAwaiter) {
    auto executor = coro::SerialExecutor::create();
    auto scheduled = executor->schedule(coro::TaskOrValue<int> {failing()});
    executor->drain();
    EXPECT_THROW(executor->syncWait(awaitIt(std::move(scheduled))), std::runtime_error);
}

TEST(TaskOrValue, AwaitedFromAnotherExecutor) {
    auto runner = coro::SerialExecutor::create();
    auto awaiter = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    auto scheduled = runner->schedule(coro::TaskOrValue<int> {work(started)});
    EXPECT_EQ(awaiter->syncWait(awaitIt(std::move(scheduled))), 42);
    EXPECT_TRUE(started);
}

TEST(TaskOrValue, VoidTaskAndValue) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    auto scheduled = executor->schedule(coro::TaskOrValue<void> {voidWork(started)});
    executor->drain();
    EXPECT_TRUE(started);
    executor->syncWait(awaitVoid(std::move(scheduled)));

    auto value = executor->schedule(coro::TaskOrValue<void> {});
    EXPECT_TRUE(value.isValue());
    executor->syncWait(awaitVoid(std::move(value)));
}

TEST(TaskOrValue, CopiesOfATaskShareIt) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<int> runs = 0;
    auto original = executor->schedule(coro::TaskOrValue<int> {counted(runs)});
    auto copy = original;
    EXPECT_TRUE(copy.isTask());
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(original))), 42);
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(copy))), 42);
    EXPECT_EQ(runs, 1);
}

TEST(TaskOrValue, CopyAssignedTaskIsShared) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<int> runs = 0;
    auto original = executor->schedule(coro::TaskOrValue<int> {counted(runs)});
    coro::TaskOrValue<int> copy {7};
    copy = original;
    EXPECT_TRUE(copy.isTask());
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(copy))), 42);
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(original))), 42);
    EXPECT_EQ(runs, 1);
}

TEST(TaskOrValue, DroppedCopyLeavesTheTaskRunning) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<int> runs = 0;
    auto original = executor->schedule(coro::TaskOrValue<int> {counted(runs)});
    {
        auto copy = original;
    }
    executor->drain();
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(original))), 42);
}

TEST(TaskOrValue, CopiesOfAFailedTaskEachThrow) {
    auto executor = coro::SerialExecutor::create();
    auto original = executor->schedule(coro::TaskOrValue<int> {failing()});
    auto copy = original;
    executor->drain();
    EXPECT_THROW(executor->syncWait(awaitIt(std::move(original))), std::runtime_error);
    EXPECT_THROW(executor->syncWait(awaitIt(std::move(copy))), std::runtime_error);
}

TEST(TaskOrValue, CopiesOfAValueHoldTheirOwn) {
    auto executor = coro::SerialExecutor::create();
    coro::TaskOrValue<std::string> original {std::string {"value"}};
    auto copy = original;
    EXPECT_TRUE(copy.isValue());
    // awaiting a value moves it out of the awaited TaskOrValue only
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(copy))), "value");
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(original))), "value");
}

TEST(TaskOrValue, CopiesOfAVoidTaskShareIt) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    auto original = executor->schedule(coro::TaskOrValue<void> {voidWork(started)});
    auto copy = original;
    executor->syncWait(awaitVoid(std::move(original)));
    executor->syncWait(awaitVoid(std::move(copy)));
    EXPECT_TRUE(started);

    coro::TaskOrValue<void> value;
    auto valueCopy = value;
    EXPECT_TRUE(valueCopy.isValue());
    executor->syncWait(awaitVoid(std::move(valueCopy)));
}

TEST(TaskOrValue, AReadyValueIsTakenWithoutAwaiting) {
    coro::TaskOrValue<std::unique_ptr<int>> value {std::make_unique<int>(7)};
    ASSERT_TRUE(value.isValue());
    const auto taken = value.takeValue();
    ASSERT_TRUE(taken);
    EXPECT_EQ(*taken, 7);

    std::atomic<bool> started = false;
    coro::TaskOrValue<int> task {work(started)};
    EXPECT_THROW(task.takeValue(), std::bad_variant_access);
    EXPECT_FALSE(started);
}

TEST(TaskOrValue, ReadyWhenItHoldsAValueOrAFinishedTask) {
    EXPECT_TRUE(coro::TaskOrValue<int> {7}.ready());
    EXPECT_TRUE(coro::TaskOrValue<void> {}.ready());

    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    coro::TaskOrValue<int> lazy {work(started)};
    EXPECT_FALSE(lazy.ready());

    auto scheduled = executor->schedule(std::move(lazy));
    executor->drain();
    EXPECT_TRUE(scheduled.ready());

    std::atomic<bool> voidStarted = false;
    auto voidScheduled = executor->schedule(coro::TaskOrValue<void> {voidWork(voidStarted)});
    executor->drain();
    EXPECT_TRUE(voidScheduled.ready());
}

TEST(TaskOrValue, TaskIsReachable) {
    auto executor = coro::SerialExecutor::create();
    std::atomic<bool> started = false;
    coro::TaskOrValue<int> taskOrValue {work(started)};
    auto task = executor->schedule(std::move(taskOrValue.task()));
    EXPECT_EQ(executor->syncWait(std::move(task)), 42);

    const coro::TaskOrValue<int> value {7};
    EXPECT_THROW((void)value.task(), std::bad_variant_access);
    const coro::TaskOrValue<void> noTask;
    EXPECT_THROW((void)noTask.task(), std::bad_variant_access);
}

namespace {

coro::Task<int> stopTokenIs(coro::StopToken expected) {
    auto token = co_await coro::currentStopToken;
    co_return token == expected ? 1 : 0;
}

coro::Task<void> voidStopTokenIs(coro::StopToken expected, std::atomic<bool>& matched) {
    auto token = co_await coro::currentStopToken;
    matched = token == expected;
}

} // namespace

// The stop token set on a TaskOrValue holding a task is kept by the task, rather than inherited from its awaiter.
TEST(TaskOrValue, SetStopTokenIsKeptByTheTask) {
    coro::StopSource own;
    coro::StopSource awaiter;
    auto executor = coro::SerialExecutor::create();

    auto pinned = coro::TaskOrValue<int> {stopTokenIs(own.token())}.setStopToken(own.token());
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(pinned)).setStopToken(awaiter.token())), 1);

    coro::TaskOrValue<int> inheriting {stopTokenIs(awaiter.token())};
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(inheriting)).setStopToken(awaiter.token())), 1);

    std::atomic<bool> matched = false;
    coro::TaskOrValue<void> pinnedVoid {voidStopTokenIs(own.token(), matched)};
    pinnedVoid.setStopToken(own.token());
    executor->syncWait(awaitVoid(std::move(pinnedVoid)).setStopToken(awaiter.token()));
    EXPECT_TRUE(matched);
}

TEST(TaskOrValue, ContextSettersLeaveAValueAsIs) {
    coro::StopSource stop;
    auto value = coro::TaskOrValue<int> {7}
                     .setStopToken(stop.token())
                     .setUserData(nullptr)
                     .setContext(coro::TaskContext {stop.token(), nullptr});
    ASSERT_TRUE(value.isValue());
    EXPECT_EQ(value.takeValue(), 7);

    coro::TaskOrValue<void> noTask;
    noTask.setStopToken(stop.token());
    noTask.setUserData(nullptr);
    noTask.setContext(coro::TaskContext {stop.token(), nullptr});
    EXPECT_TRUE(noTask.isValue());
}

namespace {

coro::Task<int> awaitChained(coro::StopToken token) {
    co_return co_await coro::TaskOrValue<int> {stopTokenIs(token)}.setStopToken(token);
}

coro::Task<int> awaitNamedTwice(coro::TaskOrValue<int> named) {
    // a named TaskOrValue is copied by co_await, copies of a task share it
    int first = co_await named;
    int second = co_await named;
    co_return first + second;
}

} // namespace

// The setters return the TaskOrValue, which is passed straight on to an executor or to co_await.
TEST(TaskOrValue, ChainedSettersPassStraightOn) {
    coro::StopSource own;
    auto executor = coro::SerialExecutor::create();

    auto scheduled = executor->schedule(coro::TaskOrValue<int> {stopTokenIs(own.token())}.setStopToken(own.token()));
    EXPECT_EQ(executor->syncWait(awaitIt(std::move(scheduled))), 1);

    EXPECT_EQ(executor->syncWait(awaitChained(own.token())), 1);

    std::atomic<int> runs = 0;
    EXPECT_EQ(executor->syncWait(awaitNamedTwice(coro::TaskOrValue<int> {counted(runs)})), 84);
    EXPECT_EQ(runs, 1);
    EXPECT_EQ(executor->syncWait(awaitNamedTwice(coro::TaskOrValue<int> {21})), 42);
}

// One holding a value which can not be copied is passed on with std::move.
TEST(TaskOrValue, MoveOnlyValueIsMovedOn) {
    coro::StopSource stop;
    auto executor = coro::SerialExecutor::create();

    coro::TaskOrValue<std::unique_ptr<int>> value {std::make_unique<int>(7)};
    value.setStopToken(stop.token()).setUserData(nullptr);
    auto scheduled = executor->schedule(std::move(value));
    ASSERT_TRUE(scheduled.isValue());
    const auto taken = scheduled.takeValue();
    ASSERT_TRUE(taken);
    EXPECT_EQ(*taken, 7);
}
