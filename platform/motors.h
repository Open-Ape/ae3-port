// When a controller has to be told what its motors do.
#pragma once

#include <cstdint>
#include <optional>

namespace platform {

struct Force { // of the two motors, as the game orders it
    std::uint8_t small = 0, large = 0;
    Force() = default;
    // The console's small motor only knows on and off. Today's motors can all take a strength.
    Force(bool on, std::uint8_t strength, unsigned percent = 100)
        : small(static_cast<std::uint8_t>(on ? (255 * percent + 50) / 100 : 0)),
          large(static_cast<std::uint8_t>((strength * percent + 50) / 100)) {}
    bool operator==(const Force&) const = default;
};

// The times are seconds of any clock that does not jump back.
class Motors {
public:
    static constexpr double patience = 1.0; // so long an order counts. The game gives it anew with each picture
    static constexpr double again = 1.0;    // a controller stops by itself after some seconds, and by radio an order can get lost

    void order(Force force, double now) { ordered_ = force, ordered_at_ = now; }

    // What has to be sent now, if anything. Without the focus the motors rest.
    [[nodiscard]] std::optional<Force> due(double now, bool focused) {
        const Force wanted = focused && now - ordered_at_ <= patience ? ordered_ : Force{};
        const bool changed = wanted != sent_;
        if (!changed && (now - sent_at_ < again || (still_ && wanted == Force{}))) return {};
        still_ = !changed; // the order to stop is sent twice
        sent_ = wanted, sent_at_ = now;
        return wanted;
    }

    // It must be asked again soon, because the end of an order comes without a call.
    [[nodiscard]] bool busy() const { return sent_ != Force{} || !still_; }

private:
    Force ordered_, sent_;
    double ordered_at_ = -1e9, sent_at_ = -1e9;
    bool still_ = true;
};

} // namespace platform
