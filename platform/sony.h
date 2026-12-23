// The reports of DualSense and DualShock 4, by USB and by Bluetooth. Only bytes: nothing here talks to a device.
//
// Where the numbers come from: the Linux driver hid-playstation.c (Sony) and SDL's drivers for both controllers describe the
// same fields. No code was taken from either.
#pragma once

#include "motors.h"
#include "pad_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace platform::sony {

enum class Model { dualsense, dualshock4 };
enum class Link { usb, bluetooth };

// Nothing if it is not a report with buttons, too short, or if its check sum is wrong.
[[nodiscard]] std::optional<Controls> read_report(Model model, Link link, std::span<const std::uint8_t> report);

// `counter` goes up with each one: a DualSense throws away a report with the number of the last one. `new_firmware`: a DualSense
// from 2.36 on has a better way to imitate the old motors.
[[nodiscard]] std::vector<std::uint8_t> rumble_report(Model model, Link link, Force force, std::uint8_t counter, bool new_firmware);

// Reading one of these makes a controller send whole reports by Bluetooth. Before, it sends short ones. Descriptions of the
// DualShock 4 disagree about which of the two it is, so both are read.
[[nodiscard]] inline std::span<const std::uint8_t> waking_features(Model model) {
    static constexpr std::uint8_t dualsense[]{0x05}, dualshock4[]{0x02, 0x05};
    return model == Model::dualsense ? std::span<const std::uint8_t>(dualsense) : dualshock4;
}

// The usual CRC-32 over the kind of transfer, which is not in the report, and then the report without its last four bytes.
constexpr std::uint8_t kind_input = 0xA1, kind_output = 0xA2;
[[nodiscard]] std::uint32_t check_sum(std::uint8_t kind, std::span<const std::uint8_t> bytes);

} // namespace platform::sony
