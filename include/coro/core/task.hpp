#pragma once

#include "promise.hpp"
#include "handle.hpp"

namespace coro {

class Executor;

/**
 * Asynchronous task wrapping underlying C++ coroutine.
 * Task is designed to be a return value from the C++ coroutine.
 * Task is lazy, meaning it needs to be scheduled on executor to start working. It can be scheduled explicitly via the
 * executor functions or it will be scheduled automatically when co_await(ed) from another task.
 */
template <typename R>
class Task {
public:
    using Type = R;
    using promise_type = Promise<R>;

public:
    Task() = default;

    Task(CoroHandle handle)
        : _handle(std::move(handle)) {}

public:
    Task(const Task&) = default;
    Task& operator=(const Task&) = default;
    Task(Task&&) = default;
    Task& operator=(Task&&) = default;

public:
    void reset() {
        _handle.reset();
    }

    bool ready() const {
        return promise().finished();
    }

    explicit operator bool() const {
        return static_cast<bool>(_handle);
    }

public:
    // A task which is not scheduled on an executor inherits the context of its first awaiter. A field which is set by
    // one of the setters below is kept instead, while the fields which are not set are still inherited.
    // So a task can be given its own stop token and still get the user data of whoever awaits it.
    // The context is to be set before the task is scheduled or awaited, the running task reads it unguarded.
    // Each setter returns the task, so the calls can be chained and passed on:
    // executor->schedule(work().setStopToken(t))

    const StopToken& stopToken() const {
        return promise().context.stopToken;
    }

    Task& setStopToken(StopToken token) {
        promise().setStopToken(std::move(token));
        return *this;
    }

    const UserData::Ref& userData() const {
        return promise().context.userData;
    }

    Task& setUserData(UserData::Ref userData) {
        promise().setUserData(std::move(userData));
        return *this;
    }

    const TaskContext& context() const {
        return promise().context;
    }

    Task& setContext(const TaskContext& context) {
        promise().setContext(context);
        return *this;
    }

    CoroHandle handle() const {
        return _handle;
    }

private:
    friend struct Awaitable<Task>;
    promise_type& promise() {
        return _handle.promise<promise_type>();
    }

    const promise_type& promise() const {
        return _handle.promise<promise_type>();
    }

private:
    CoroHandle _handle;
};

} // namespace coro
