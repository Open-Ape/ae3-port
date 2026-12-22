#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace openape {

struct PadState {
    bool connected{};
    std::uint16_t held{}; // Set bits mean pressed. The adapter encodes guest polarity.
    std::uint8_t left_x{128}, left_y{128}, right_x{128}, right_y{128};
};

// One latch per port. Repeated reads between publications see the same sample.
class Pad {
public:
    void publish(PadState state) {
        std::lock_guard lock(mutex_);
        sample_ = state.connected ? state : PadState{};
    }

    [[nodiscard]] PadState sample() const {
        std::lock_guard lock(mutex_);
        return sample_;
    }

private:
    mutable std::mutex mutex_;
    PadState sample_;
};

// A signal before the waiter starts is still observable. No implicit clock.
class SyncEvent {
public:
    void signal() {
        {
            std::lock_guard lock(mutex_);
            ++count_;
        }
        changed_.notify_all();
    }

    [[nodiscard]] std::uint64_t count() const {
        std::lock_guard lock(mutex_);
        return count_;
    }

    [[nodiscard]] bool wait_after(std::uint64_t seen, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, timeout, [&] { return count_ > seen; });
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::uint64_t count_{};
};

struct SyncEvents {
    SyncEvent vblank_start;
    SyncEvent vblank_end;
    SyncEvent draw_complete;
};

} // namespace openape
