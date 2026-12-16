#pragma once

#include "callback.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace coro {

class StopError : public std::runtime_error {
public:
    StopError()
        : std::runtime_error("Stop was requested via stop token.") {}
};

class StopToken;

class StopState : public std::enable_shared_from_this<StopState> {
public:
    using Ptr = std::shared_ptr<StopState>;

private:
    friend class StopSource;
    struct Tag {};

public:
    StopState(Tag, std::exception_ptr&& exception) {
        _exception = exception ? std::move(exception) : std::make_exception_ptr(StopError {});
    }

public:
    void requestStop() noexcept {
        std::scoped_lock lock {_mutex};
        _stopRequested.store(true);
        auto callbacks = std::move(_callbacks);
        for (const auto& weakCB : callbacks) {
            auto callback = weakCB.lock();
            if (callback) {
                callback->invoke();
            }
        }
    }

    bool stopRequested() const noexcept {
        return _stopRequested.load();
    }

    void addStopCallback(Callback::WeakRef&& callbackWeak) {
        std::scoped_lock lock {_mutex};
        if (_stopRequested) {
            auto callbackRef = callbackWeak.lock();
            if (callbackRef) {
                callbackRef->invoke();
            }
        } else {
            if (_callbacks.size() >= _pruneAt) {
                pruneExpiredCallbacks();
            }
            _callbacks.push_back(std::move(callbackWeak));
        }
    }

    std::exception_ptr exception() const {
        return _exception;
    }

private:
    // A token which is never stopped can outlive many waits, each of which leaves an expired callback behind.
    // They are dropped once the list has doubled since the last pruning, so the list stays within twice the number
    // of the callbacks which are still alive, at an amortized constant cost per added callback.
    void pruneExpiredCallbacks() {
        std::erase_if(_callbacks, [](const Callback::WeakRef& callback) { return callback.expired(); });
        _pruneAt = std::max(kMinPruneAt, 2 * _callbacks.size());
    }

private:
    static constexpr std::size_t kMinPruneAt = 16;

    std::atomic<bool> _stopRequested = false;
    std::vector<Callback::WeakRef> _callbacks;
    std::size_t _pruneAt = kMinPruneAt;
    std::exception_ptr _exception;
    std::mutex _mutex;
};

class StopToken {
public:
    StopToken() = default;
    StopToken(std::nullptr_t)
        : StopToken() {}

    StopToken(const StopToken&) = default;
    StopToken(StopToken&&) = default;
    StopToken& operator=(const StopToken&) = default;
    StopToken& operator=(StopToken&&) = default;

public:
    bool stopRequested() const noexcept {
        return _state && _state->stopRequested();
    }

    void throwIfStopped() const {
        if (stopRequested()) {
            throwException();
        }
    }

    void throwException() const {
        std::rethrow_exception(exception());
    }

    std::exception_ptr exception() const {
        return _state->exception();
    }

    void reset() {
        _state.reset();
    }

public:
    void addStopCallback(Callback::WeakRef callback) {
        if (_state) {
            _state->addStopCallback(std::move(callback));
        }
    }

    Callback::Ref addStopCallback(Callback::Func func) {
        if (!_state) {
            return Callback::Ref {};
        }
        auto result = Callback::create(std::move(func));
        addStopCallback(result);
        return result;
    }

    bool operator==(const StopToken& other) const {
        return _state == other._state;
    }

    explicit operator bool() const {
        return static_cast<bool>(_state);
    }

private:
    friend class StopSource;
    StopToken(StopState::Ptr state)
        : _state(std::move(state)) {}

private:
    StopState::Ptr _state;
};

class StopSource {
public:
    StopSource(std::exception_ptr exception = nullptr) {
        reset(std::move(exception));
    }

public:
    StopToken token() const noexcept {
        return StopToken {_state};
    }

    void requestStop() noexcept {
        _state->requestStop();
    }

    bool stopRequested() const noexcept {
        return _state->stopRequested();
    }

    void reset() {
        _state = std::make_shared<StopState>(StopState::Tag {}, _state->exception());
    }

    void reset(std::exception_ptr exception) {
        _state = std::make_shared<StopState>(StopState::Tag {}, std::move(exception));
    }

private:
    StopState::Ptr _state;
};

} // namespace coro
