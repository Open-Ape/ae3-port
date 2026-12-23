// One controller of today. Its own thread, or one that it shares, talks to the device; the game only takes what is there.
#pragma once

#include "motors.h"
#include "pad_state.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace platform {

[[nodiscard]] double seconds(); // a clock that does not jump

class Controller {
public:
    explicit Controller(std::string name, std::string serial = {});
    virtual ~Controller() = default;
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    // For the game: these return at once.
    [[nodiscard]] Controls controls() const { return now_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool gone() const { return gone_.load(std::memory_order_acquire); }
    void order(Force force);

    [[nodiscard]] std::uint32_t id() const { return id_; } // never 0, never used twice
    [[nodiscard]] const std::string& name() const { return name_; }
    [[nodiscard]] const std::string& serial() const { return serial_; }

protected:
    void publish(const Controls& controls) { now_.store(controls, std::memory_order_relaxed); }
    void leave(); // it has been unplugged
    [[nodiscard]] std::optional<Force> force_due(bool focused);
    [[nodiscard]] bool motors_busy() const;

private:
    std::string name_, serial_;
    std::uint32_t id_;
    std::atomic<Controls> now_{};
    std::atomic<bool> gone_{false};
    mutable std::mutex lock_; // held for some additions, never while a device is asked
    Motors motors_;
    static_assert(std::atomic<Controls>::is_always_lock_free);
};

} // namespace platform
