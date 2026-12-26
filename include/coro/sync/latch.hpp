#pragma once

#include "../core/executor.hpp"
#include "../core/promise_base.hpp"
#include "../core/traits.hpp"

#include "../detail/containers.hpp"

#include <memory>

namespace coro {

namespace detail {
class LatchAwaitable;
class LatchState;
using LatchStateRef = std::shared_ptr<LatchState>;
} // namespace detail

/**
 * @brief A synchronization primitive that allows coroutines to wait until a specified count of events
 * has occurred. Once the count reaches zero, all coroutines waiting on the latch are resumed.
 *
 * @code
 * // coroutine 0
 * Latch latch{3};
 * co_await latch;
 * // coroutine 1
 * latch.count_down();
 * @endcode
 */
class Latch {
public:
    Latch(std::ptrdiff_t count)
        : _state(std::make_shared<detail::LatchState>(count)) {}

    /**
     * @brief Decrements the latch counter and resumes awaiting coroutines
     *        when/if the count reaches zero or negative.
     */
    void count_down(std::ptrdiff_t n = 1);

private:
    friend class detail::LatchAwaitable;
    const detail::LatchStateRef& state() const {
        return _state;
    }

private:
    detail::LatchStateRef _state;
};

namespace detail {

class LatchState : public std::enable_shared_from_this<LatchState> {
public:
    using Ref = std::shared_ptr<LatchState>;

    LatchState(std::ptrdiff_t count)
        : _count(count) {}

    void count_down(std::ptrdiff_t n = 1);

    bool signaled() const {
        std::scoped_lock lock {_mutex};
        return _count <= 0;
    }

    /// Queues the awaitable unless the latch is signaled; false if it is.
    bool queue(detail::LatchAwaitable* awaitable);

    void remove(const detail::LatchAwaitable* awaitable) {
        std::scoped_lock lock {_mutex};
        _awaiters.erase(awaitable);
    }

private:
    std::ptrdiff_t _count;
    detail::Deque<detail::LatchAwaitable*> _awaiters;
    mutable std::mutex _mutex;
};

class LatchAwaitable {
private:
    friend await_ready_trait<Latch>;
    LatchAwaitable(const Latch& latch, const PromiseBase& promise)
        : _state(latch._state)
        , _executor(promise.executor)
        , _stopToken(promise.context.stopToken) {}

public:
    bool await_ready() noexcept {
        return _state->signaled();
    }

    template <typename Promise>
    bool await_suspend(std::coroutine_handle<Promise> continuation) noexcept {
        _continuation = CoroHandle::fromTypedHandle(continuation);
        return _state->queue(this);
    }

    void await_resume() {
        if (_stopToken.stopRequested()) {
            _state->remove(this);
            _stopToken.throwException();
        }
    }

private:
    friend class LatchState;
    /// Called with the latch mutex held, so that the latch can not signal before the executor knows of the wait.
    void waitForSignal() {
        _executor->external(_continuation);
    }

    void latchSignaled() {
        // The coroutine can finish, destroying this awaitable, before schedule() returns.
        const auto executor = _executor;
        executor->schedule(_continuation);
    }

private:
    LatchState::Ref _state;
    Executor::Ref _executor;
    CoroHandle _continuation;
    StopToken _stopToken;
};

inline bool LatchState::queue(detail::LatchAwaitable* awaitable) {
    std::scoped_lock lock {_mutex};
    if (_count <= 0) {
        return false;
    }
    awaitable->waitForSignal();
    _awaiters.pushBack(awaitable);
    return true;
}

inline void LatchState::count_down(std::ptrdiff_t n) {
    // A notified awaiter can drop the last Latch referring to this state. Declared before the lock, so that
    // the state is destroyed after the mutex is released, and assigned only by the call which notifies.
    LatchState::Ref self;
    std::scoped_lock lock {_mutex};
    _count -= n;
    if (_count <= 0) {
        self = shared_from_this();
        while (true) {
            auto next = _awaiters.popFront().value_or(nullptr);
            if (!next) break;
            next->latchSignaled();
        }
    }
}

} // namespace detail

inline void Latch::count_down(std::ptrdiff_t n) {
    _state->count_down(n);
}

template <>
struct await_ready_trait<Latch> {
    static detail::LatchAwaitable await_transform(const PromiseBase& promise, const Latch& latch) {
        return detail::LatchAwaitable {latch, promise};
    }
};

} // namespace coro
