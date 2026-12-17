#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

namespace coro {

class Callback {
public:
    using Ref = std::shared_ptr<Callback>;
    using WeakRef = std::weak_ptr<Callback>;
    using Func = std::function<void()>;

public:
    static Ref create(Func function) {
        return std::make_shared<Callback>(Tag {}, std::move(function));
    }

    /// Runs the function on the first call only, even when several threads call at once; later calls do nothing.
    void invoke() noexcept {
        if (_invoked.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        // Taken out before it runs, as running it can release the last reference to this callback.
        Func function = std::exchange(_function, nullptr);
        try {
            function();
        } catch (...) {
        }
    }

private:
    struct Tag {};

public:
    Callback(Tag, Func&& function)
        : _function(std::move(function)) {}

private:
    Func _function;
    std::atomic<bool> _invoked = false;
};

} // namespace coro
