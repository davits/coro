#include <coro/core/stop.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <vector>

// An expired stop callback is invisible from outside of the stop state, except for the memory it keeps:
// a weak reference keeps the shared block of its callback allocated. So the callbacks here share a block which is
// allocated by a counting allocator, and the blocks still allocated are those the stop state keeps.

namespace {

struct Blocks {
    long live = 0;
};

template <typename T>
struct CountingAllocator {
    using value_type = T;

    explicit CountingAllocator(Blocks* blocks)
        : blocks(blocks) {}

    template <typename U>
    CountingAllocator(const CountingAllocator<U>& other)
        : blocks(other.blocks) {}

    T* allocate(std::size_t count) {
        ++blocks->live;
        return std::allocator<T> {}.allocate(count);
    }

    void deallocate(T* block, std::size_t count) {
        --blocks->live;
        std::allocator<T> {}.deallocate(block, count);
    }

    template <typename U>
    bool operator==(const CountingAllocator<U>& other) const {
        return blocks == other.blocks;
    }

    Blocks* blocks;
};

/// A stop callback whose shared block is counted in `blocks` for as long as a reference to it, weak or not, is kept.
coro::Callback::Ref countedCallback(Blocks& blocks, coro::Callback::Func func) {
    struct Holder {
        coro::Callback::Ref callback;
    };
    auto holder = std::allocate_shared<Holder>(CountingAllocator<Holder> {&blocks},
                                               Holder {coro::Callback::create(std::move(func))});
    return coro::Callback::Ref {holder, holder->callback.get()};
}

constexpr int kWaits = 10'000;

/// Adds the callbacks one by one and drops each right after, as waits which are over do.
void addAndDropCallbacks(coro::StopToken& token, Blocks& blocks, int count) {
    for (int i = 0; i < count; ++i) {
        auto callback = countedCallback(blocks, [] {});
        token.addStopCallback(coro::Callback::WeakRef {callback});
    }
}

} // namespace

// Each wait on a token which is never stopped adds a callback, which expires once the wait is over.
// The expired ones must not pile up for as long as the token lives.
TEST(StopCallbacks, ExpiredCallbacksAreDropped) {
    // declared first, as the stop state counts the blocks it frees while it is destroyed
    Blocks blocks;
    coro::StopSource source;
    auto token = source.token();

    addAndDropCallbacks(token, blocks, kWaits);
    EXPECT_LT(blocks.live, 64) << "blocks kept by expired stop callbacks";
}

TEST(StopCallbacks, LiveCallbacksAreKept) {
    Blocks blocks;
    Blocks liveBlocks;
    coro::StopSource source;
    auto token = source.token();

    constexpr int kLive = 100;
    int invoked = 0;
    std::vector<coro::Callback::Ref> live;
    live.reserve(kLive);
    for (int i = 0; i < kLive; ++i) {
        live.push_back(countedCallback(liveBlocks, [&invoked] { ++invoked; }));
        token.addStopCallback(coro::Callback::WeakRef {live.back()});
    }

    addAndDropCallbacks(token, blocks, kWaits);
    // the list holds at most twice the live callbacks, so about as many expired ones may be kept
    EXPECT_LT(blocks.live, 2 * kLive + 64) << "blocks kept by expired stop callbacks";

    source.requestStop();
    EXPECT_EQ(invoked, kLive);
}

TEST(StopCallbacks, CallbackAddedAfterStopRunsAtOnce) {
    Blocks blocks;
    coro::StopSource source;
    auto token = source.token();
    addAndDropCallbacks(token, blocks, kWaits);
    source.requestStop();

    int invoked = 0;
    auto callback = token.addStopCallback([&invoked] { ++invoked; });
    EXPECT_EQ(invoked, 1);
}
