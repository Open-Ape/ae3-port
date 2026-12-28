#pragma once

#include "clock.h"
#include <string_view>

namespace ae3 {

// Names are the archive leaf names seen by FILE3. Avoid changing unrelated
// disc traffic, especially streamed movies and music in other scenes.
constexpr bool quick_read(std::string_view name, bool station, bool transitions)
{
    if (station && name.size() == 10 && name.starts_with("space_") && name[6] >= 'b' && name[6] <= 'j' &&
        (name.ends_with(".hd") || name.ends_with(".bd"))) return true;
    return transitions && (name == "ui_travel.pck.sz" || name == "gm_g_rcc_1.pck.sz" || name == "gm_b_rcc_1.pck.sz" ||
                           name == "s_0_retake.hd" || name == "s_0_retake.mid" || name == "s_0_retake.bd" ||
                           name == "seaside.hd" || name == "seaside.bd");
}

// A stage can finish loading between its first two calls to the display routine.
// Ignore that one long interval for the game's decision to skip alternate draws.
class StageEntry {
public:
    void begin() { state_ = State::first; }

    [[nodiscard]] bool display(std::uint64_t now)
    {
        if (state_ == State::first) {
            first_ = now;
            state_ = State::second;
        } else if (state_ == State::second) {
            state_ = State::idle;
            return now >= first_ && now - first_ >= PictureClock::field_start(2);
        }
        return false;
    }

private:
    enum class State { idle, first, second };
    State state_ = State::idle;
    std::uint64_t first_ = 0;
};

} // namespace ae3
