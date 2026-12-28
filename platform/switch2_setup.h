// One setup exchange at a time on the controller's bulk interface.
#pragma once

#include "switch2.h"

#include <algorithm>
#include <initializer_list>

namespace platform::switch2 {

// Asks for the calibration of the sticks and lets the controller send its reports. False: it cannot be used now, and the next search tries again.
// `again`: an earlier search has failed with this controller. The first time a missing answer about the calibration is a reason to wait for the next search,
// because it may only have been late. If there is none the next time either, the controller is used without it, as SDL does it from the first time on:
// a stick that has told nothing keeps its middle values. They are less exact, and better than no controller.
template<class Pipe>
bool start(Pipe& pipe, Sticks& sticks, bool again) {
    using Byte = std::uint8_t;
    std::array<Byte, 80> reply{};
    // An answer to an earlier question may still be on the way. Nothing is asked before the pipe is quiet.
    const auto quiet = [&] {
        for (unsigned n = 0; pipe.read(reply); ++n)
            if (n == 15) return false;
        return true;
    };
    if (!quiet()) return false;
    std::size_t received = 0;
    const auto command = [&](Byte group, Byte operation, std::initializer_list<Byte> payload = {}) {
        std::array<Byte, 28> packet{group, 0x91, 0, operation, 0, static_cast<Byte>(payload.size())};
        if (payload.size() > packet.size() - 8) return false;
        std::ranges::copy(payload, packet.begin() + 8);
        if (!pipe.write(std::span(packet).first(8 + payload.size()))) return false;
        received = pipe.read(reply);
        return received >= 8 && reply[0] == group && reply[3] == operation;
    };
    const auto calibration = [&](Calibration& stick, Byte factory, Byte user) {
        // Read-only flash command. A user calibration with the marker overrides the factory one.
        // All four reads have the same command ID. After a missing answer nobody can tell which stick the next one belongs to, so none is asked for any more.
        if (!command(2, 1, {0, 0, 0, 0, factory, 0x30, 1, 0})) return false;
        if (received == 80)
            stick.load(std::span(reply).subspan(16 + 40, 9));
        if (!command(2, 1, {0, 0, 0, 0, user, 0xc0, 0x1f, 0})) return false;
        if (received == 80 && reply[16] == 0xb2 && reply[17] == 0xa1)
            stick.load(std::span(reply).subspan(18, 9));
        return true;
    };
    if ((!calibration(sticks.left, 0x80, 0x40) || !calibration(sticks.right, 0xc0, 0x80)) && !(again && quiet())) return false;
    // USB sequence documented by SDL. The roles of 07/01, 11/01 and 01/0c are unknown.
    return command(7, 1) && command(12, 2, {39, 0, 0, 0}) && command(17, 1) &&
           command(10, 8, {1, 255, 255, 255, 255, 255, 255, 255, 255, 53, 0, 70, 0, 0, 0, 0, 0, 0, 0, 0}) &&
           command(12, 4, {39, 0, 0, 0}) && command(1, 12) && command(1, 1) &&
           command(8, 2, {1, 0, 0, 0}) && command(3, 10, {5, 0, 0, 0}) &&
           command(3, 13, {1, 0, 255, 255, 255, 255, 255, 255});
}

} // namespace platform::switch2
