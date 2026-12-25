// Synthetic USB reports. No controller, disc or recorded input needed.
#include "check.h"

#include "polled_controllers.h"
#include "switch2.h"
#include "ports.h"

#include <algorithm>

using namespace platform;

namespace {

using Report = std::array<std::uint8_t, 64>;

Report resting() {
    Report bytes{5};
    bytes[13] = bytes[16] = 0x80;
    bytes[12] = bytes[15] = 0x08;
    return bytes;
}

void test_buttons() {
    auto bytes = resting();
    CHECK(switch2::read(bytes, {}) == Controls{});
    for (unsigned size = 0; size < bytes.size(); ++size)
        CHECK(!switch2::read(std::span(bytes).first(size), {}));
    bytes[0] = 1;
    CHECK(!switch2::read(bytes, {}));

    constexpr unsigned expected[]{
        0x8000, 0x1000, 0x4000, 0x2000, 0, 0, 0x0800, 0x0200,
        1, 8, 4, 2, 0, 0, 0, 0,
        0x40, 0x10, 0x20, 0x80, 0, 0, 0x0400, 0x0100,
    };
    for (unsigned i = 0; i < 24; ++i) {
        bytes = resting();
        bytes[5 + i / 8] = static_cast<std::uint8_t>(1u << (i % 8));
        auto state = switch2::read(bytes, {}).value();
        SAME(state.buttons, expected[i]);
        SAME(state.l2, i == 23 ? 255 : 0);
        SAME(state.r2, i == 7 ? 255 : 0);
    }
    bytes[5] = bytes[6] = bytes[7] = bytes[8] = 255;
    SAME(switch2::read(bytes, {})->buttons, 0xffff);
}

void test_sticks() {
    auto bytes = resting();
    bytes[11] = 80; // inside the dead zone
    CHECK(switch2::read(bytes, {})->left == Stick{});
    bytes[11] = 0;
    bytes[12] = 0xf0;
    bytes[13] = 0xff;
    bytes[14] = 0xff;
    bytes[15] = 0x0f;
    bytes[16] = 0;
    CHECK(switch2::read(bytes, {})->left == Stick{0, 0});
    CHECK(switch2::read(bytes, {})->right == Stick{255, 255});

    // Different travel on each side. The centre is (0x734, 0x856).
    switch2::Calibration calibration;
    constexpr std::array<std::uint8_t, 9> data{0x34, 0x67, 0x85, 0, 4, 0x50, 0, 3, 0x60};
    calibration.load(data);
    SAME(calibration.centre.x, 0x734);
    SAME(calibration.centre.y, 0x856);
    CHECK(calibration.stick(calibration.centre) == Stick{});
    CHECK(calibration.stick({0xb34, 0x856}) == Stick{255, 128});
    CHECK(calibration.stick({0x434, 0x856}) == Stick{0, 128});
    CHECK(calibration.stick({0x734, 0xd56}) == Stick{128, 0});
    CHECK(calibration.stick({0x734, 0x256}) == Stick{128, 255});
    calibration.load(std::span(data).first(8));
    calibration.load(Report{});
    SAME(calibration.centre.x, 0x734);
}

void test_players() {
    Ports ports;
    auto bytes = resting();
    ports.see(1, {}, switch2::read(bytes, {}).value());
    SAME(ports.at(0), 0);
    bytes[5] = 4; // B
    const auto action = switch2::read(bytes, {}).value();
    ports.see(2, {}, action);
    ports.see(1, {}, action);
    SAME(ports.at(0), 2);
    SAME(ports.at(1), 1);
    ports.gone(2);
    ports.see(3, {}, action);
    SAME(ports.at(0), 3);
    SAME(ports.at(1), 1);
}

void test_motors() {
    const auto off = switch2::rumble({}, 16);
    const auto low = switch2::rumble({false, 255}, 0);
    const auto high = switch2::rumble({true, 0}, 0);
    const auto both = switch2::rumble({true, 255}, 31);
    SAME(off[1], 0x50);
    SAME(low[6], 0x71);
    SAME(high[6], 0);
    SAME(low[3], 1);
    SAME(high[3], 0x15);
    CHECK(switch2::rumble({false, 100}, 0)[6] < low[6]);
    CHECK(switch2::rumble({false, 100}, 0)[6] > off[6]);
    constexpr std::array<std::uint8_t, 7> start{2, 0x5f, 0x87, 0x15, 0x27, 0x51, 0x71};
    CHECK(std::equal(start.begin(), start.end(), both.begin()));
    CHECK(std::equal(both.begin() + 1, both.begin() + 7, both.begin() + 17));
    CHECK(std::all_of(both.begin() + 23, both.end(), [](auto b) { return b == 0; }));
}

} // namespace

int main() {
    test_buttons();
    test_sticks();
    test_players();
    test_motors();
    CHECK(served_already({L"hid#vid_057e&pid_2069&mi_00"}, 0x057e, 0x2069));
    CHECK(!served_already({L"hid#vid_057e&pid_2009&mi_00"}, 0x057e, 0x2009));
    CHECK(!served_already({L"hid#vid_057e&pid_2069"}, 0x057e, 0x2069));
    return result("Switch 2 Pro Controller");
}
