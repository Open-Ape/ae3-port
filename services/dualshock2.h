// The controller itself: a DualShock 2 as it answers on the serial line. It keeps its settings (mode, motors,
// pressures) for as long as it has power, and that is why the drivers in pads.cpp talk to it instead of just taking
// the buttons: what a pad reports depends on what it was told before.
#pragma once

#include "service.h"

#include <array>
#include <cstdint>
#include <span>

namespace services {

class DualShock2 {
public:
    // The second byte of every answer. Its lower half is the number of 16-bit words that follow the third byte.
    static constexpr std::uint8_t id_digital = 0x41, id_analog = 0x73, id_pressure = 0x79, id_settings = 0xF3;
    static constexpr std::uint8_t good = 0x5A; // the last byte of a setting that was accepted

    enum class Command : std::uint8_t {
        reference_voltage = 0x40,
        ask_pressures = 0x41,
        report = 0x42,
        settings = 0x43, // 1: open them, 0: close them; in between the id is id_settings
        set_mode = 0x44,
        ask_model = 0x45,
        ask_motor = 0x46,
        ask_combination = 0x47,
        ask_mode = 0x4C,
        assign_motors = 0x4D,
        choose_pressures = 0x4F
    };

    // `sent` is 1, the command, 0 and its data; `answer` gets as many bytes. False: nobody answers.
    bool exchange(View sent, std::span<std::uint8_t> answer, const ae3::Pad& pad);

    void power_off() { *this = DualShock2{}; }

    [[nodiscard]] bool small_motor() const { return small_ != 0; }
    [[nodiscard]] std::uint8_t large_motor() const { return large_; }
    [[nodiscard]] std::uint8_t id() const;

private:
    [[nodiscard]] std::uint8_t report_byte(std::size_t index, std::uint8_t sent, const ae3::Pad& pad);
    [[nodiscard]] std::uint8_t setting_byte(Command command, std::size_t index, std::uint8_t sent);
    void obey(Command command, View data);

    bool analog_ = false, settings_open_ = false;
    std::uint32_t pressures_ = 0; // a bit for each byte of the long report
    std::uint8_t selected_ = 0;   // which motor or mode is asked about
    std::array<std::uint8_t, 6> motors_{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; // what each sent byte of a report drives
    std::uint8_t small_ = 0, large_ = 0;
};

} // namespace services
