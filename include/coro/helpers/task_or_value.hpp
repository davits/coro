#pragma once

#include "../core/task.hpp"
#include "../core/awaitable.hpp"
#include "../core/executor.inl.hpp"

#include <variant>

namespace coro {

namespace detail {
template <typename R>
struct TaskOrValueAwaitable;
} // namespace detail

/**
 * Optimized value or task holder for cases when the value of some calculation is already known/cached.
 * Using this class for such scenarios will allow to avoid creating coroutine frame when the result is
 * already known.
 * This class itself can not serve as a coroutine frame wrapper, so no co_await/co_return from functions
 * returning TaskOrValue. However one can return both value and task from TaskOrValue function, and the
 * resulting TaskOrValue can be co_await(ed) in a most optimal way.
 *
 * Copies of a TaskOrValue holding a task share that task, as copies of a Task do: each copy can be awaited and gets
 * the result. A copy of one holding a value holds its own copy of the value; it is up to the caller not to copy
 * values that are expensive to copy. A TaskOrValue of a value type that can not be copied can not be copied either.
 */
template <typename R>
class TaskOrValue {
public:
    TaskOrValue(Task<R>&& task)
        : _data(std::move(task)) {}

    TaskOrValue(const R& r)
        : _data(r) {}

    TaskOrValue(R&& r)
        : _data(std::move(r)) {}

public:
    TaskOrValue(const TaskOrValue&) = default;
    TaskOrValue& operator=(const TaskOrValue&) = default;

    TaskOrValue(TaskOrValue&&) = default;
    TaskOrValue& operator=(TaskOrValue&&) = default;

public:
    bool isTask() const {
        return _data.index() == 0;
    }

    bool isValue() const {
        return !isTask();
    }

    /// The value, moved out when it can be: for a caller that uses a ready value (`isValue()`) without awaiting it.
    /// Throws std::bad_variant_access when this holds a task.
    R takeValue() {
        return value();
    }

private:
    Task<R>& task() {
        return std::get<0>(_data);
    }

    R value() {
        if constexpr (std::is_move_constructible_v<R>) {
            return std::move(std::get<1>(_data));
        } else {
            return std::get<1>(_data);
        }
    }

private:
    friend struct detail::TaskOrValueAwaitable<R>;
    friend class Executor;
    std::variant<Task<R>, R> _data;
};

template <>
class TaskOrValue<void> {
public:
    TaskOrValue(Task<void>&& task)
        : _data(std::move(task)) {}

    TaskOrValue()
        : _data(std::monostate {}) {}

public:
    TaskOrValue(const TaskOrValue&) = default;
    TaskOrValue& operator=(const TaskOrValue&) = default;

    TaskOrValue(TaskOrValue&&) = default;
    TaskOrValue& operator=(TaskOrValue&&) = default;

public:
    bool isTask() const {
        return _data.index() == 0;
    }

    bool isValue() const {
        return !isTask();
    }

private:
    Task<void>& task() {
        return std::get<0>(_data);
    }

private:
    friend struct detail::TaskOrValueAwaitable<void>;
    friend class Executor;
    std::variant<Task<void>, std::monostate> _data;
};
namespace detail {

template <typename R>
struct TaskOrValueAwaitable {
    TaskOrValueAwaitable(TaskOrValue<R>&& tv, StopToken stopToken) {
        if (tv.isTask()) {
            _awaitable = Awaitable<Task<R>> {std::move(tv.task()), std::move(stopToken)};
        } else {
            if constexpr (std::is_same_v<R, void>) {
                _awaitable = ReadyAwaitable<void> {};
            } else {
                _awaitable = ReadyAwaitable<R> {tv.value()};
            }
        }
    }

    bool await_ready() noexcept {
        return !isTask() || taskAwaitable().await_ready();
    }

    template <typename Promise>
    bool await_suspend(std::coroutine_handle<Promise> continuation) noexcept {
        // forward the result, awaited task might be already finished in which case it must not suspend
        return taskAwaitable().await_suspend(continuation);
    }

    R await_resume() {
        if (isTask()) {
            return taskAwaitable().await_resume();
        } else {
            return readyAwaitable().await_resume();
        }
    }

private:
    bool isTask() const {
        return _awaitable.index() == 1;
    }

    Awaitable<Task<R>>& taskAwaitable() {
        return std::get<1>(_awaitable);
    }

    ReadyAwaitable<R>& readyAwaitable() {
        return std::get<2>(_awaitable);
    }

private:
    std::variant<std::monostate, Awaitable<Task<R>>, ReadyAwaitable<R>> _awaitable;
};

} // namespace detail

template <typename R>
struct await_ready_trait<TaskOrValue<R>> {
    static detail::TaskOrValueAwaitable<R> await_transform(const PromiseBase& promise, TaskOrValue<R>&& awaitable) {
        return {std::move(awaitable), promise.context.stopToken};
    }
};

template <typename R>
TaskOrValue<R> Executor::schedule(TaskOrValue<R>&& taskOrValue) {
    if (taskOrValue.isTask()) {
        return TaskOrValue<R> {schedule(std::move(taskOrValue.task()))};
    }
    return std::move(taskOrValue);
}

template <typename R>
TaskOrValue<R> Executor::next(TaskOrValue<R>&& taskOrValue) {
    if (taskOrValue.isTask()) {
        return TaskOrValue<R> {next(std::move(taskOrValue.task()))};
    }
    return std::move(taskOrValue);
}

} // namespace coro
