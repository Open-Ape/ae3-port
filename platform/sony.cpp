#include "sony.h"

namespace platform::sony {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t whole = 78; // a report by Bluetooth; Windows may hand it over in a longer buffer
constexpr double rest = 0.065;    // see README.md: what two real controllers did in an hour of play

double axis(std::uint8_t v) { return (v - 128) / (v < 128 ? 128.0 : 127.0); }

// Both have the same three bytes of buttons.
void read_buttons(Physical& c, std::uint8_t first, std::uint8_t second, std::uint8_t third) {
    using namespace button;
    constexpr std::uint16_t cross_pad[]{up, up | right, right, right | down, down, down | left, left, left | up};
    if (const auto direction = first & 0x0F; direction < 8) c.buttons |= cross_pad[direction]; // 8: nothing
    constexpr std::uint16_t faces[]{square, cross, circle, triangle};
    for (unsigned i = 0; i < 4; ++i)
        if (first >> (4 + i) & 1) c.buttons |= faces[i];
    if (third & 1) c.buttons |= home;
    if (third & 2) c.buttons |= touchpad;
    // Bits 2 and 3 are the triggers: they come with their way, for all controllers in the same manner.
    constexpr std::uint16_t others[]{l1, r1, 0, 0, select, start, l3, r3};
    for (unsigned i = 0; i < 8; ++i)
        if (second >> i & 1) c.buttons |= others[i];
}

void read_sticks(Reading& c, Bytes four) {
    c.sticks(axis(four[0]), axis(four[1]), axis(four[2]), axis(four[3]), rest);
}

// DualShock 4, and the short report that both send by Bluetooth until they are woken.
Reading read_old(Bytes b) {
    Reading c;
    read_sticks(c, b);
    read_buttons(c.now, b[4], b[5], b[6]);
    c.triggers(b[7], b[8]);
    return c;
}

Reading read_dualsense(Bytes b) {
    Reading c;
    read_sticks(c, b);
    read_buttons(c.now, b[7], b[8], b[9]);
    if (b[9] & 4) c.now.buttons |= button::mute;
    c.triggers(b[4], b[5]);
    return c;
}

bool correct(Bytes report) {
    if (report.size() < whole) return false;
    const auto sum = check_sum(kind_input, report.first(whole - 4));
    for (std::size_t i = 0; i < 4; ++i)
        if (report[whole - 4 + i] != static_cast<std::uint8_t>(sum >> (8 * i))) return false;
    return true;
}

} // namespace

std::uint32_t check_sum(std::uint8_t kind, Bytes bytes) {
    std::uint32_t sum = 0xFFFFFFFF;
    const auto add = [&sum](std::uint8_t byte) {
        sum ^= byte;
        for (int i = 0; i < 8; ++i) sum = sum >> 1 ^ (sum & 1 ? 0xEDB88320 : 0);
    };
    add(kind);
    for (const auto byte : bytes) add(byte);
    return ~sum;
}

std::optional<Reading> read_report(Model model, Link link, Bytes report) {
    if (report.size() < 10) return {};
    const bool dualsense = model == Model::dualsense;
    if (report[0] == 0x01) {
        if (!dualsense || link != Link::usb) return read_old(report.subspan(1));
        if (report.size() < 11) return {};
        return read_dualsense(report.subspan(1));
    }
    if (link == Link::usb) return {};
    if (report[0] == 0x31 && dualsense && correct(report)) return read_dualsense(report.subspan(2));
    if (report[0] == 0x11 && !dualsense && correct(report)) return read_old(report.subspan(3));
    return {};
}

std::vector<std::uint8_t> rumble_report(Model model, Link link, Force force, std::uint8_t counter, bool new_firmware) {
    const bool usb = link == Link::usb;
    std::vector<std::uint8_t> r;
    if (model == Model::dualsense) {
        r.resize(usb ? 48 : whole);
        const std::size_t at = usb ? 1 : 3;
        if (usb) r[0] = 0x02;
        else r[0] = 0x31, r[1] = static_cast<std::uint8_t>(counter << 4), r[2] = 0x10;
        r[at] = new_firmware ? 0x02 : 0x03; // the motors belong to us, not to the sound channels; bit 0: the old way
        r[at + 2] = force.small, r[at + 3] = force.large;
        if (new_firmware) r[at + 38] = 0x04; // the new way
    } else {
        r.resize(usb ? 32 : whole);
        const std::size_t at = usb ? 1 : 3;
        if (usb) r[0] = 0x05;
        else r[0] = 0x11, r[1] = 0xC4; // with check sum, and a report every 4 ms
        r[at] = 0x01; // only the motors, the light stays as it is
        r[at + 3] = force.small, r[at + 4] = force.large;
    }
    if (!usb) {
        const auto sum = check_sum(kind_output, Bytes(r).first(whole - 4));
        for (std::size_t i = 0; i < 4; ++i) r[whole - 4 + i] = static_cast<std::uint8_t>(sum >> (8 * i));
    }
    return r;
}

} // namespace platform::sony
