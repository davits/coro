#include <coro/coro.hpp>
#include <coro/executors/serial_executor.hpp>
#include <coro/sleep.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

namespace {

class Data : public coro::UserData {};

coro::Task<coro::TaskContext> reportContext() {
    co_return co_await coro::currentContext;
}

/// Awaits the given task from a task which has the given context, the way a lazy task is usually started.
coro::Task<coro::TaskContext> awaitWithin(coro::Task<coro::TaskContext> task) {
    co_return co_await std::move(task);
}

coro::TaskContext awaitedFrom(const coro::TaskContext& awaiterContext, coro::Task<coro::TaskContext> task) {
    auto executor = coro::SerialExecutor::create();
    return executor->syncWait(awaitWithin(std::move(task)).setContext(awaiterContext));
}

struct Contexts {
    coro::StopSource awaiterStop;
    coro::StopSource ownStop;
    coro::TaskContext awaiter {awaiterStop.token(), std::make_shared<Data>()};
    coro::TaskContext own {ownStop.token(), std::make_shared<Data>()};
};

} // namespace

TEST(Context, NothingSetIsInherited) {
    Contexts c;
    auto context = awaitedFrom(c.awaiter, reportContext());
    EXPECT_EQ(context.stopToken, c.awaiter.stopToken);
    EXPECT_EQ(context.userData, c.awaiter.userData);
}

TEST(Context, SetStopTokenIsKeptAndUserDataInherited) {
    Contexts c;
    auto context = awaitedFrom(c.awaiter, reportContext().setStopToken(c.own.stopToken));
    EXPECT_EQ(context.stopToken, c.own.stopToken);
    EXPECT_EQ(context.userData, c.awaiter.userData);
}

TEST(Context, SetEmptyStopTokenIsKept) {
    Contexts c;
    auto context = awaitedFrom(c.awaiter, reportContext().setStopToken({}));
    EXPECT_FALSE(context.stopToken);
    EXPECT_EQ(context.userData, c.awaiter.userData);
}

TEST(Context, SetUserDataIsKeptAndStopTokenInherited) {
    Contexts c;
    auto context = awaitedFrom(c.awaiter, reportContext().setUserData(c.own.userData));
    EXPECT_EQ(context.stopToken, c.awaiter.stopToken);
    EXPECT_EQ(context.userData, c.own.userData);
}

TEST(Context, SetContextIsKept) {
    Contexts c;
    auto context = awaitedFrom(c.awaiter, reportContext().setContext(c.own));
    EXPECT_EQ(context.stopToken, c.own.stopToken);
    EXPECT_EQ(context.userData, c.own.userData);
}

TEST(Context, DisabledInheritanceKeepsTheContextAsIs) {
    Contexts c;
    auto task = reportContext();
    task.handle().promise().enableContextInheritance(false);
    auto context = awaitedFrom(c.awaiter, std::move(task));
    EXPECT_FALSE(context.stopToken);
    EXPECT_EQ(context.userData, nullptr);
}

TEST(Context, EnabledInheritanceReplacesTheSetFields) {
    Contexts c;
    auto task = reportContext().setContext(c.own);
    task.handle().promise().enableContextInheritance(true);
    auto context = awaitedFrom(c.awaiter, std::move(task));
    EXPECT_EQ(context.stopToken, c.awaiter.stopToken);
    EXPECT_EQ(context.userData, c.awaiter.userData);
}

TEST(Context, SettersChainOnANamedTask) {
    Contexts c;
    auto task = reportContext();
    task.setStopToken(c.own.stopToken).setUserData(c.own.userData);
    auto context = awaitedFrom(c.awaiter, task);
    EXPECT_EQ(context.stopToken, c.own.stopToken);
    EXPECT_EQ(context.userData, c.own.userData);
}

namespace {

coro::Task<int> sharedWork(std::atomic<int>& finished) {
    co_await coro::sleep(100);
    ++finished;
    co_return 42;
}

coro::Task<int> awaitShared(coro::Task<int> task) {
    co_return co_await task;
}

} // namespace

// A shared task given its own stop token is started by its first awaiter but is not stopped with it:
// the stopped awaiter gets the stop error, the other awaiter gets the result.
TEST(Context, StoppingTheFirstAwaiterLeavesASharedTaskRunning) {
    std::atomic<int> finished = 0;
    auto shared = sharedWork(finished).setStopToken({});

    coro::StopSource first;
    auto executor = coro::SerialExecutor::create();
    auto firstResult = executor->future(awaitShared(shared).setStopToken(first.token()));
    auto secondResult = executor->future(awaitShared(shared));

    using namespace std::chrono_literals;
    std::this_thread::sleep_for(30ms);
    first.requestStop();

    EXPECT_THROW((void)firstResult.get(), coro::StopError);
    EXPECT_EQ(secondResult.get(), 42);
    EXPECT_EQ(finished, 1);
}

// Without its own stop token the shared task inherits the stop token of its first awaiter and is stopped with it.
TEST(Context, StoppingTheFirstAwaiterStopsASharedTaskWhichInherits) {
    std::atomic<int> finished = 0;
    auto shared = sharedWork(finished);

    coro::StopSource first;
    auto executor = coro::SerialExecutor::create();
    auto firstResult = executor->future(awaitShared(shared).setStopToken(first.token()));
    auto secondResult = executor->future(awaitShared(shared));

    using namespace std::chrono_literals;
    std::this_thread::sleep_for(30ms);
    first.requestStop();

    EXPECT_THROW((void)firstResult.get(), coro::StopError);
    EXPECT_THROW((void)secondResult.get(), coro::StopError);
    EXPECT_EQ(finished, 0);
}
