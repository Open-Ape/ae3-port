#pragma once
// A drawing ticket includes the commands before the picture and the optional
// pictures after it. Keep wall time on this thread, outside the game's clock.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <utility>

namespace renderer {

struct DrawingCost {
    enum Step : unsigned {
        submit, prepare, pipeline, texture, sharpening, upload, idle, extra, wait, resize, latency, present, count
    };
    static constexpr const char *names[] = {
        "submit", "prepare lists", "pipeline", "texture", "mip checks", "upload", "GPU wait",
        "extra pictures", "frame wait", "resize buffers", "queue depth", "Present"
    };
    static_assert(std::size(names) == count);
    using Clock = std::chrono::steady_clock;
    std::array<Clock::duration, count> times{};
    struct Store {
        std::size_t count = 0, bytes = 0;
        std::uint64_t made = 0, dropped = 0;
        bool available = false;
    } store;
    double queue_ms = 0; // actual blocking calls on the swap chain, including missed deadlines
    unsigned timeouts = 0, extra_misses = 0, occluded = 0;

    double ms(unsigned i) const { return std::chrono::duration<double, std::milli>(times[i]).count(); }
    unsigned longest() const {
        return static_cast<unsigned>(std::max_element(times.begin(), times.end()) - times.begin());
    }
};

// Nested scopes charge each interval once. No lock, heap allocation or timer
// per primitive. Only completed tickets cross the thread boundary.
class DrawingStep {
    using Clock = DrawingCost::Clock;
    // The watchdog reads just this tag if the drawing thread never returns.
    static inline thread_local std::atomic<unsigned> *watch_ = nullptr;
    struct Timeline {
        DrawingCost cost;
        DrawingCost::Step step;
        Clock::time_point since;

        void change(DrawingCost::Step next) {
            const auto now = Clock::now();
            if (step != DrawingCost::count) cost.times[step] += now - since;
            since = now;
            step = next;
            if (watch_) watch_->store(next, std::memory_order_relaxed);
        }
    };
    static inline thread_local Timeline line_{{}, DrawingCost::count, {}};
    DrawingCost::Step previous_;

public:
    explicit DrawingStep(DrawingCost::Step step) : previous_(line_.step) { line_.change(step); }
    DrawingStep(const DrawingStep &) = delete;
    DrawingStep &operator=(const DrawingStep &) = delete;
    ~DrawingStep() { line_.change(previous_); }

    static void watch(std::atomic<unsigned> &tag) { watch_ = &tag; }
    static void textures(DrawingCost::Store store) { line_.cost.store = store; }
    static void queue(double seconds, bool missed, bool extra) {
        line_.cost.queue_ms += seconds * 1000;
        if (missed) ++(extra ? line_.cost.extra_misses : line_.cost.timeouts);
    }
    static void occluded() { ++line_.cost.occluded; }

    static DrawingCost finish() {
        line_.change(line_.step);
        return std::exchange(line_.cost, DrawingCost{});
    }
};

} // namespace renderer
