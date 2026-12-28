// One entry for each way Windows can reach a controller. Only Pads changes these, under its list lock.
#pragma once

#include "controller.h"

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace platform {

struct Source {
    std::shared_ptr<Controller> controller;
    unsigned player = 0; // 1, 2, or 0 while it has no place
    bool spare = false;  // another connection to the same controller is used

    // What it said in this field. All of them are asked at the same moment.
    bool there = false;
    Latest latest;
    Controls mapped;
};

// Game thread. Sample both ports together, before merging the keyboard.
[[nodiscard]] std::array<std::optional<Controls>, 2> assign_players(std::span<Source> sources, const Settings& settings, bool awake, double now);

} // namespace platform
