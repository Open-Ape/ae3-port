// One controller of today. Its own thread, or one that it shares, talks to the device; the game only takes what is there.
#pragma once

#include "layout.h"
#include "motors.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace platform {

[[nodiscard]] double seconds(); // a clock that does not jump

// Stable text for the settings, without putting a Windows path or a radio address into the list.
[[nodiscard]] std::string device_token(std::wstring_view path);

// The menu and questions can miss a whole tap between polls. Remember each
// down separately, even after release or a newer report from another button.
struct FaceHistory {
    struct Down {
        double when = -1e9;
        std::uint64_t sequence = 0;
        bool operator==(const Down&) const = default;
    };
    Down cross{}, circle{}, left{}; // Left also has a two-press confirmation in F1.
    bool operator==(const FaceHistory&) const = default;
};

// What a controller has said last.
struct Latest {
    Reading reading;
    bool silent = true; // nothing has come yet, or nothing for half a second: it is out of reach
    // The last press: which buttons went down, and when. Triggers are left out, because they have a way and no moment.
    std::uint32_t press = 0;
    double pressed = -1e9;
    FaceHistory faces{};
};

class Controller {
public:
    Controller(std::string name, std::string model, std::string connection, std::string token);
    virtual ~Controller() = default;
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    // For the game: these return at once.
    [[nodiscard]] Latest latest() const { const std::lock_guard hold(lock_); return latest_; }
    [[nodiscard]] bool gone() const { return gone_.load(std::memory_order_acquire); }
    void order(Force force);
    // A program makes it up. It can be the copy of another controller that is here too, as Steam and DS4Windows make them.
    [[nodiscard]] bool made_up() const { return made_up_.load(std::memory_order_relaxed); }
    // The XInput slot count can implicate every pad. Only Steam's own identification singles one out.
    [[nodiscard]] bool from_steam() const { return steam_.load(std::memory_order_relaxed); }

    const std::string name, model, connection, id; // two connections to one controller have the same ID

protected:
    void publish(const Reading& reading, double when = seconds());
    void fall_silent(); // it is at rest until something comes again
    void leave();       // it has been unplugged
    void set_made_up(bool yes, bool steam = false) {
        steam_.store(steam, std::memory_order_relaxed);
        made_up_.store(yes, std::memory_order_relaxed);
    }
    [[nodiscard]] std::optional<Force> force_due(bool focused);
    [[nodiscard]] bool motors_busy() const;

private:
    Latest latest_;
    std::atomic<bool> gone_{false}, made_up_{false}, steam_{false};
    mutable std::mutex lock_; // held for some additions, never while a device is asked
    Motors motors_;
};

} // namespace platform
