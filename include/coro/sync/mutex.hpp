#pragma once

#include "../core/executor.hpp"
#include "../core/promise_base.hpp"
#include "../core/traits.hpp"
#include "../detail/containers.hpp"

#include <coroutine>

namespace coro {

class ScopedLock;
namespace detail {
class MutexAwaitable;
}

/**
 * Asynchronous mutex working on the first come first served basis.
 * Example usage: `auto lock = co_await mutex;`
 * co_await-ing to the mutex will return ScopedLock, which will unlock
 * the mutex when goes out of the scope.
 * When one coroutine has the lock all subsequent coroutines requesting the lock
 * will be suspended and queued. When the lock is released the next queued
 * coroutine will be given then lock and resumed on its executor.
 */
class Mutex {
public:
    Mutex() = default;

    ~Mutex() {
        if (!_awaiters.empty()) {
            std::abort();
        }
    }

private:
    friend detail::MutexAwaitable;
    friend ScopedLock;

    /// Try to lock the mutex and return whether the attempt was sucessfull
    bool try_lock() {
        std::scoped_lock lock {_mutex};
        if (_locked) return false;
        _locked = true;
        return true;
    }

    /// Unlock mutex allowing next queued or incoming awaiter to lock it.
    void unlock();

    /// Lock mutex if it is not currenlty locked, queue awaiter otherwise
    /// returns true if lock didn't succeed and awaiter was queued, false otherwise.
    bool lock_or_queue(detail::MutexAwaitable* awaiter);

    /// Dequeue an awaiter which is no longer interested in the lock, cancelled one for instance.
    /// Returns whether it was still queued, meaning that the lock has not been passed to it.
    bool dequeue(detail::MutexAwaitable* awaiter) {
        std::scoped_lock lock {_mutex};
        return _awaiters.erase(awaiter) != 0;
    }

private:
    detail::Deque<detail::MutexAwaitable*> _awaiters;
    mutable std::mutex _mutex;
    bool _locked = false;
};

class ScopedLock {
private:
    friend detail::MutexAwaitable;
    ScopedLock(Mutex* mutex)
        : _mutex(mutex) {}

public:
    // Move only
    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;
    ScopedLock(ScopedLock&&) = default;
    ScopedLock& operator=(ScopedLock&&) = default;

public:
    ~ScopedLock() {
        reset();
    }

    void reset() {
        if (_mutex) {
            _mutex->unlock();
            _mutex = nullptr;
        }
    }

private:
    Mutex* _mutex;
};

namespace detail {

class MutexAwaitable {
private:
    friend await_ready_trait<Mutex>;

    MutexAwaitable(Mutex* mutex, const PromiseBase& promise)
        : _mutex(mutex)
        , _executor(promise.executor)
        , _stopToken(promise.context.stopToken) {}

public:
    bool await_ready() noexcept {
        return _mutex->try_lock();
    }

    template <typename Promise>
    bool await_suspend(std::coroutine_handle<Promise> continuation) noexcept {
        _continuation = CoroHandle::fromTypedHandle(continuation);
        _queued = _mutex->lock_or_queue(this);
        return _queued;
    }

    ScopedLock await_resume() {
        // Being resumed while still queued means the lock was never passed to us, so it must not be
        // released here. Dequeueing under the mutex of the Mutex also settles the race against unlock().
        if (_queued && _mutex->dequeue(this)) {
            _stopToken.throwIfStopped();
            // cancellation is the only thing which resumes a queued awaiter, should not reach here
            std::abort();
        }
        ScopedLock lock {_mutex};
        _stopToken.throwIfStopped();
        return lock;
    }

private:
    friend class ::coro::Mutex;
    /// Called with the mutex of the Mutex held, so that the lock can not be passed on before the executor knows of
    /// the wait.
    void wait_for_lock() {
        _wake = _executor->external(_continuation);
    }

    void mutex_available() {
        _wake->invoke();
    }

private:
    Mutex* _mutex;
    Executor::Ref _executor;
    CoroHandle _continuation;
    Callback::Ref _wake;
    StopToken _stopToken;
    bool _queued = false;
};

} // namespace detail

inline bool Mutex::lock_or_queue(detail::MutexAwaitable* awaiter) {
    std::scoped_lock lock {_mutex};
    if (!_locked) {
        _locked = true;
        return false;
    }
    awaiter->wait_for_lock();
    _awaiters.pushBack(awaiter);
    return true;
}

inline void Mutex::unlock() {
    std::scoped_lock lock {_mutex};
    auto* awaiter = _awaiters.popFront().value_or(nullptr);
    if (awaiter) {
        // since this is a first come first serve mutex
        // if there is an awaiter in the queue pass lock to it without unlocking
        awaiter->mutex_available();
    } else {
        _locked = false;
    }
}

template <>
struct await_ready_trait<Mutex> {
    static detail::MutexAwaitable await_transform(const PromiseBase& promise, Mutex& mutex) {
        return detail::MutexAwaitable {&mutex, promise};
    }
};

} // namespace coro
