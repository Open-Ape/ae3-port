// A driver that accepts made-up reports and never opens a device.
#pragma once

#include "pads.h"

class Fake final : public platform::Controller {
public:
    using Controller::Controller;
    using Controller::fall_silent;
    using Controller::force_due;
    using Controller::leave;
    using Controller::publish;
    using Controller::set_made_up;
    void send(platform::Physical report, double when = platform::seconds()) { publish(platform::Reading(report), when); }
};

inline platform::Pads::Options made_up(const platform::Settings& settings) {
    platform::Pads::Options options;
    options.search = false;
    options.settings = &settings;
    options.focused = [] { return true; };
    options.key_down = [](std::uint8_t) { return false; };
    return options;
}
