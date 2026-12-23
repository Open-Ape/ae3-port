#include "dualshock2.h"

#include <algorithm>

namespace services {
namespace {

constexpr std::size_t header = 3; // the bytes before the data
constexpr std::uint8_t drives_small = 0, drives_large = 1;

} // namespace

std::uint8_t DualShock2::id() const {
    if (settings_open_) return id_settings;
    if (!analog_) return id_digital;
    return pressures_ ? id_pressure : id_analog;
}

bool DualShock2::exchange(View sent, std::span<std::uint8_t> answer, const ae3::Pad& pad) {
    std::ranges::fill(answer, std::uint8_t{0xFF});
    if (sent.size() < 2 || answer.size() < sent.size() || sent[0] != 1) return false; // 1: a pad is meant, not a card
    const auto command = static_cast<Command>(sent[1]);
    // Outside of the settings only two commands exist. The pad takes the first byte and then falls silent; the line
    // counts that as an answer.
    const bool always = command == Command::report || command == Command::settings;
    if ((sent[1] & 0xF0) != 0x40 || (!always && !settings_open_)) return true;

    const std::uint8_t now = id();
    answer[1] = now;
    if (sent.size() < header) return true;
    answer[2] = good;
    const std::size_t end = std::min<std::size_t>(sent.size(), header + (now & 0x0Fu) * 2);
    const bool reports = !settings_open_ || command == Command::report;
    for (std::size_t i = header; i < end; ++i)
        answer[i] = reports ? report_byte(i - header, sent[i], pad) : setting_byte(command, i - header, sent[i]);
    std::fill(answer.begin() + static_cast<std::ptrdiff_t>(end), answer.end(), std::uint8_t{0});
    obey(command, sent.subspan(header, end - header));
    return true;
}

std::uint8_t DualShock2::report_byte(std::size_t index, std::uint8_t sent, const ae3::Pad& pad) {
    if (index < motors_.size()) {
        if (motors_[index] == drives_small) small_ = sent;
        if (motors_[index] == drives_large) large_ = sent;
    }
    if (index < 2) return static_cast<std::uint8_t>(~pad.buttons >> (index * 8)); // on the line a pressed button is 0
    if (index < 6) return pad.sticks[index - 2];
    return index < 18 ? pad.pressure[index - 6] : std::uint8_t{0};
}

std::uint8_t DualShock2::setting_byte(Command command, std::size_t index, std::uint8_t sent) {
    using Six = std::array<std::uint8_t, 6>;
    const auto from = [index](const Six& bytes) { return bytes[index]; };
    if (index == 0 && (command == Command::ask_motor || command == Command::ask_mode)) selected_ = sent;
    const std::uint8_t lamp = analog_ ? 1 : 0;
    switch (command) {
    case Command::reference_voltage: return from({0, 0, 2, 0, 0, good});
    case Command::ask_pressures: return analog_ ? from({0xFF, 0xFF, 3, 0, 0, good}) : std::uint8_t{0};
    case Command::ask_model: return from({3, 2, lamp, 2, 1, 0}); // model, modes, analog now, motors, combinations
    case Command::ask_motor: return selected_ == 0 ? from({0, 0, 1, 2, 0, 10}) : from({0, 0, 1, 1, 1, 20});
    case Command::ask_combination: return from({0, 0, 2, 0, 1, 0});
    case Command::ask_mode: return selected_ == 0 ? from({0, 0, 0, 4, 0, 0}) : from({0, 0, 0, 7, 0, 0});
    case Command::assign_motors: return motors_[index]; // the old ones
    case Command::choose_pressures: return from({0, 0, 0, 0, 0, good});
    default: return 0;
    }
}

void DualShock2::obey(Command command, View data) {
    if (data.empty()) return;
    if (command == Command::settings) {
        settings_open_ = data[0] == 1;
        return;
    }
    if (!settings_open_) return;
    if (command == Command::set_mode && data[0] < 2) analog_ = data[0] == 1;
    if (command == Command::assign_motors)
        std::ranges::copy(data.first(std::min(data.size(), motors_.size())), motors_.begin());
    if (command == Command::choose_pressures) pressures_ = word(data, 0) & 0xFFFFFF;
}

} // namespace services
