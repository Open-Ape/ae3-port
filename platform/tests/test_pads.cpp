// Controllers without a controller: reports made byte by byte, values of XInput, a clock that the test turns.
#include "check.h"

#include "controller.h"
#include "motors.h"
#include "pads.h"
#include "polled_controllers.h"
#include "fake_pad.h"
#include "settings.h"
#include "sony.h"
#include "sony_controllers.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

using namespace platform;
using sony::Link;
using sony::Model;

namespace {

const Settings usual;

// --- reports ---------------------------------------------------------------------------------------------------------------

struct Device {
    Model model;
    Link link;
    const char* name;
    std::size_t size;
    std::uint8_t number;
    std::size_t sticks, buttons, triggers; // where they are in the whole report
};
constexpr Device devices[]{
    {Model::dualsense, Link::usb, "DualSense, USB", 64, 0x01, 1, 8, 5},
    {Model::dualsense, Link::bluetooth, "DualSense, Bluetooth", 78, 0x31, 2, 9, 6},
    {Model::dualshock4, Link::usb, "DualShock 4, USB", 64, 0x01, 1, 5, 8},
    {Model::dualshock4, Link::bluetooth, "DualShock 4, Bluetooth", 78, 0x11, 3, 7, 10},
    {Model::dualsense, Link::bluetooth, "DualSense, Bluetooth, short", 10, 0x01, 1, 5, 8},
    {Model::dualshock4, Link::bluetooth, "DualShock 4, Bluetooth, short", 10, 0x01, 1, 5, 8},
};

using Report = std::vector<std::uint8_t>;

Report resting(const Device& d) {
    Report r(d.size);
    r[0] = d.number;
    std::fill_n(r.begin() + static_cast<std::ptrdiff_t>(d.sticks), 4, std::uint8_t{0x80});
    r[d.buttons] = 0x08;
    return r;
}

Report& seal(const Device& d, Report& r) {
    if (d.size != 78) return r;
    const auto sum = sony::check_sum(0xA1, std::span(r).first(74));
    for (std::size_t i = 0; i < 4; ++i) r[74 + i] = static_cast<std::uint8_t>(sum >> (8 * i));
    return r;
}

Controls read(const Device& d, Report r) {
    const auto got = sony::read_report(d.model, d.link, seal(d, r));
    CHECK(got.has_value());
    return got.value_or(Reading{}).controls(usual.controller, usual);
}

void test_reports() {
    // The check value that every description of CRC-32 gives for "123456789".
    const std::uint8_t digits[]{'2', '3', '4', '5', '6', '7', '8', '9'};
    SAME(sony::check_sum('1', digits), 0xCBF43926u);

    for (const auto& d : devices) {
        const int before = failures;
        CHECK(read(d, resting(d)) == Controls{});
        const auto one = [&](std::size_t at, std::uint8_t value) {
            auto r = resting(d);
            r[at] = value;
            return read(d, r);
        };
        // The cross, all eight directions.
        constexpr std::uint16_t around[]{0x10, 0x30, 0x20, 0x60, 0x40, 0xC0, 0x80, 0x90};
        for (std::uint8_t i = 0; i < 8; ++i) SAME(one(d.buttons, i).buttons, around[i]);
        // Square, cross, circle, triangle; then L1 R1 (L2 R2) Create Options L3 R3.
        constexpr std::uint16_t faces[]{0x8000, 0x4000, 0x2000, 0x1000};
        for (unsigned i = 0; i < 4; ++i) SAME(one(d.buttons, static_cast<std::uint8_t>(0x08 | 0x10 << i)).buttons, faces[i]);
        constexpr std::uint16_t others[]{0x0400, 0x0800, 0, 0, 0x0001, 0x0008, 0x0002, 0x0004};
        for (unsigned i = 0; i < 8; ++i) SAME(one(d.buttons + 1, static_cast<std::uint8_t>(1 << i)).buttons, others[i]);
        // The menu sees these even when the usual mapping ignores them. In a short report the upper
        // six bits are a counter, never the mute button.
        SAME(one(d.buttons + 2, 0xFF).buttons, 0);
        auto extra = resting(d);
        extra[d.buttons + 2] = 0xff;
        const auto physical = sony::read_report(d.model, d.link, seal(d, extra)).value().now;
        SAME(physical.buttons, button::home | button::touchpad | (d.model == Model::dualsense && d.size != 10 ? button::mute : 0));
        if (d.model == Model::dualsense && d.link == Link::usb)
            CHECK(!sony::read_report(d.model, d.link, std::span(extra).first(10)));
        // Triggers.
        SAME(one(d.triggers, 29).buttons, 0), SAME(one(d.triggers, 29).l2, 0);
        SAME(one(d.triggers, 30).buttons, 0x0100), SAME(one(d.triggers, 30).l2, 30);
        SAME(one(d.triggers + 1, 200).buttons, 0x0200), SAME(one(d.triggers + 1, 200).r2, 200);
        SAME(one(d.triggers + 1, 255).r2, 255);
        // Both sticks, each end of each axis.
        constexpr std::uint8_t ends[][2]{{0, 0}, {255, 255}, {128, 128}, {127, 128}, {129, 128}};
        for (const auto& [raw, wanted] : ends) {
            SAME(one(d.sticks, raw).left.x, wanted), SAME(one(d.sticks + 1, raw).left.y, wanted);
            SAME(one(d.sticks + 2, raw).right.x, wanted), SAME(one(d.sticks + 3, raw).right.y, wanted);
        }
        // Everything at once.
        auto all = resting(d);
        all[d.buttons] = 0xF1, all[d.buttons + 1] = 0xFF, all[d.triggers] = all[d.triggers + 1] = 255;
        SAME(read(d, all).buttons, 0xFF3F);

        // What must not be believed.
        auto r = resting(d);
        r[d.buttons] = 0x28;
        seal(d, r);
        if (d.size == 78) {
            CHECK(sony::read_report(d.model, d.link, r).has_value());
            unsigned believed = 0; // each single wrong bit has to be noticed
            for (std::size_t bit = 8; bit < 78 * 8; ++bit) {
                auto wrong = r;
                wrong[bit / 8] ^= static_cast<std::uint8_t>(1 << bit % 8);
                believed += sony::read_report(d.model, d.link, wrong).has_value();
            }
            SAME(believed, 0u);
            CHECK(!sony::read_report(d.model, d.link, std::span(r).first(77)));
            auto longer = r; // Windows hands over 547 bytes for a DualShock 4
            longer.resize(547);
            CHECK(sony::read_report(d.model, d.link, longer) == sony::read_report(d.model, d.link, r));
        }
        CHECK(!sony::read_report(d.model, d.link, std::span(r).first(9)));
        CHECK(!sony::read_report(d.model, d.link, {}));
        r[0] = 0x99;
        CHECK(!sony::read_report(d.model, d.link, r));
        std::printf("  %-30s %s\n", d.name, failures == before ? "good" : "WRONG");
    }
}

void test_rumble_reports() {
    for (const bool firmware : {false, true}) {
        auto r = sony::rumble_report(Model::dualsense, Link::usb, {true, 0x7F}, 0, firmware);
        SAME(r.size(), 48u), SAME(r[0], 0x02), SAME(r[1], firmware ? 0x02 : 0x03), SAME(r[3], 255), SAME(r[4], 0x7F);
        SAME(r[2], 0), SAME(r[39], firmware ? 0x04 : 0x00); // no lamp, no trigger is touched
        r = sony::rumble_report(Model::dualsense, Link::bluetooth, {false, 0xFF}, 0x12, firmware);
        SAME(r.size(), 78u), SAME(r[0], 0x31), SAME(r[1], 0x20), SAME(r[2], 0x10), SAME(r[5], 0), SAME(r[6], 0xFF);
        SAME(r[41], firmware ? 0x04 : 0x00);
        const auto sum = sony::check_sum(0xA2, std::span(r).first(74));
        SAME(r[74] | r[75] << 8 | r[76] << 16 | static_cast<std::uint32_t>(r[77]) << 24, sum);
    }
    auto r = sony::rumble_report(Model::dualshock4, Link::usb, {true, 0x40}, 0, false);
    SAME(r.size(), 32u), SAME(r[0], 0x05), SAME(r[1], 0x01), SAME(r[4], 255), SAME(r[5], 0x40);
    r = sony::rumble_report(Model::dualshock4, Link::bluetooth, {true, 0x40}, 0, false);
    SAME(r.size(), 78u), SAME(r[0], 0x11), SAME(r[1], 0xC4), SAME(r[3], 0x01), SAME(r[6], 255), SAME(r[7], 0x40);
    const auto sum = sony::check_sum(0xA2, std::span(r).first(74));
    SAME(r[74] | r[75] << 8 | r[76] << 16 | static_cast<std::uint32_t>(r[77]) << 24, sum);
}

void test_paths() {
    const std::wstring usb = L"\\\\?\\hid#vid_054c&pid_0ce6&mi_03#8&1#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    const std::wstring radio = L"\\\\?\\hid#{00001124-0000-1000-8000-00805f9b34fb}_vid&0002054c_pid&05c4#8&1#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    SAME(number_in_path(usb, L"vid"), 0x054Cu), SAME(number_in_path(usb, L"pid"), 0x0CE6u);
    SAME(number_in_path(radio, L"vid"), 0x054Cu), SAME(number_in_path(radio, L"pid"), 0x05C4u);
    SAME(number_in_path(L"\\\\?\\hid#pnp0c50&col04#5", L"vid"), 0u), SAME(number_in_path(L"vid", L"vid"), 0u);
    // Where the way up through Windows' tree of devices ends: at a driver that makes controllers up, or at the computer itself.
    CHECK(software_bus(L"ROOT\\SYSTEM\\0002") && software_bus(L"ROOT\\HIDCLASS\\0000"));
    CHECK(!software_bus(L"ROOT\\ACPI_HAL\\0000") && !software_bus(L""));
    CHECK(!software_bus(L"USB\\VID_045E&PID_02FF&IG_00\\00&00&0000112233445566")); // a real one: Microsoft's newer controllers have nothing above them
    CHECK(SonyControllers::knows(0x054C, 0x09CC) && !SonyControllers::knows(0x054C, 0x0268) && !SonyControllers::knows(0x045E, 0x0CE6));
}

void test_served() {
    const std::vector<std::wstring> paths{L"\\\\?\\hid#vid_045e&pid_02ff&ig_00#1", L"\\\\?\\hid#vid_046d&pid_c21d&ig_00#1", L"\\\\?\\hid#vid_057e&pid_2009#1"};
    CHECK(served_already(paths, 0x045E, 0x0B12)); // Microsoft's by cable: the path has the driver's numbers
    CHECK(served_already(paths, 0x20D6, 0x2009)); // the same of another maker
    CHECK(served_already(paths, 0x046D, 0xC21D)), CHECK(served_already(paths, 0x054C, 0x0CE6));
    CHECK(!served_already(paths, 0x057E, 0x2009)); // only Windows.Gaming.Input knows this one
}

// --- sticks ----------------------------------------------------------------------------------------------------------------

void test_sticks() {
    const auto xinput = [](int x, int y) { return from_xinput(0, 0, 0, static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0, 0).usual_left; };
    CHECK(xinput(0, 0) == Stick{}), CHECK(xinput(2600, 0) == Stick{}), CHECK(xinput(-1500, -1500) == Stick{});
    CHECK((xinput(32767, 0) == Stick{255, 128})), CHECK((xinput(-32768, 0) == Stick{0, 128}));
    CHECK((xinput(0, 32767) == Stick{128, 0})), CHECK((xinput(0, -32768) == Stick{128, 255})); // up is 0
    // The four corners of a circle (0.707), and of the real controller that comes further (0.85).
    for (const int reach : {23170, 27852, 32767}) {
        CHECK((xinput(reach, reach) == Stick{255, 0})), CHECK((xinput(-reach, reach) == Stick{0, 0}));
        CHECK((xinput(reach, -reach) == Stick{255, 255})), CHECK((xinput(-reach, -reach) == Stick{0, 255}));
    }
    // Behind the place of rest it begins at once, but with a small step.
    const auto first = xinput(2800, 0);
    CHECK(first.x > 128 && first.x < 131 && first.y == 128);

    // The direction never changes by more than the rounding, a stronger tilt never becomes a smaller one, and the longer of the
    // two parts shows how far it is tilted.
    double worst = 0;
    for (int degree = 0; degree < 360; ++degree) {
        const double a = degree * std::numbers::pi / 180;
        int last = 0;
        for (int part = 1; part <= 100; ++part) {
            const auto s = shape_stick(part / 100.0 * std::cos(a), part / 100.0 * std::sin(a), 0.065);
            const double x = s.x < 128 ? (s.x - 128) / 128.0 : (s.x - 128) / 127.0, y = s.y < 128 ? (s.y - 128) / 128.0 : (s.y - 128) / 127.0;
            const int longest = std::max(std::abs(s.x - 128), std::abs(s.y - 128));
            CHECK(longest >= last - 1);
            last = longest;
            if (part >= 50) worst = std::max(worst, std::abs(std::remainder(std::atan2(y, x) - a, 2 * std::numbers::pi)));
        }
        CHECK(last >= 127);
    }
    std::printf("  sticks: the direction is wrong by at most %.2f degrees from half way on\n", worst * 180 / std::numbers::pi);
    CHECK(worst < 0.8 * std::numbers::pi / 180);
    CHECK(shape_stick(std::nan(""), 0, 0.1) == Stick{});
    CHECK((shape_stick(1.3, 0.2, 0.1).x == 255)); // beyond the end
}

void test_xinput_buttons() {
    constexpr std::uint16_t same[][2]{{0x0001, 0x0010}, {0x0002, 0x0040}, {0x0004, 0x0080}, {0x0008, 0x0020},
        {0x0010, 0x0008}, {0x0020, 0x0001}, {0x0040, 0x0002}, {0x0080, 0x0004}, {0x0100, 0x0400}, {0x0200, 0x0800},
        {0x1000, 0x4000}, {0x2000, 0x2000}, {0x4000, 0x8000}, {0x8000, 0x1000}};
    for (const auto& [theirs, ours] : same) SAME(from_xinput(theirs, 0, 0, 0, 0, 0, 0).now.buttons, ours);
    const auto raw = from_xinput(0, 255, 29, 0, 0, -32768, 32767);
    SAME(raw.now.r2, 29);
    const auto pulled = raw.controls(usual.controller, usual);
    SAME(pulled.buttons, 0x0100), SAME(pulled.l2, 255), SAME(pulled.r2, 0);
    CHECK((pulled.right == Stick{0, 0} && pulled.left == Stick{}));

    // Into the form of the game: each button's own pressure.
    constexpr int places[][2]{{0x20, 0}, {0x80, 1}, {0x10, 2}, {0x40, 3}, {0x1000, 4}, {0x2000, 5}, {0x4000, 6}, {0x8000, 7}, {0x400, 8}, {0x800, 9}};
    for (const auto& [bit, place] : places) {
        Controls c;
        c.buttons = static_cast<std::uint16_t>(bit);
        const auto pad = to_pad(c);
        for (int i = 0; i < 12; ++i) SAME(pad.pressure[i], i == place ? 255 : 0);
    }
    Controls c;
    c.l2 = 77, c.r2 = 200, c.right = {1, 2}, c.left = {3, 4};
    const auto pad = to_pad(c);
    SAME(pad.pressure[10], 77), SAME(pad.pressure[11], 200);
    SAME(pad.sticks[0], 1), SAME(pad.sticks[1], 2), SAME(pad.sticks[2], 3), SAME(pad.sticks[3], 4);
}

// --- motors and ports ------------------------------------------------------------------------------------------------------

void test_motors() {
    const Force strong{true, 200}, none{};
    Motors m;
    CHECK(!m.due(0, true)), CHECK(!m.busy()); // nothing is sent to a controller that nobody has asked to rumble
    m.order(strong, 10);
    CHECK(m.due(10, true) == strong), CHECK(!m.due(10.01, true)), CHECK(m.busy());
    // The game repeats the order with each picture. The controller hears it once a second.
    int sent = 0;
    for (double t = 10; t < 15; t += 0.0167) m.order(strong, t), sent += m.due(t, true).has_value();
    CHECK(sent >= 4 && sent <= 5);
    // The game stops. (The last order was at 14.99.)
    std::optional<Force> stop;
    double when = 0;
    for (double t = 15; t < 20 && !stop; t += 0.02)
        if (const auto f = m.due(t, true); f == none) stop = f, when = t;
    CHECK(stop && when > 15.95 && when < 16.05);
    CHECK(!m.due(when + 0.5, true)), CHECK(m.due(when + 1.1, true) == none), CHECK(!m.due(when + 5, true)), CHECK(!m.busy()); // twice, then rest

    // The window loses the focus.
    m.order(strong, 30), CHECK(m.due(30, true) == strong);
    m.order(strong, 30.1), CHECK(m.due(30.1, false) == none);
    for (double t = 30.2; t < 31; t += 0.1) m.order(strong, t), CHECK(!m.due(t, false));
    m.order(strong, 31), CHECK(m.due(31, true) == strong); // and it goes on
    m.order(none, 31.1), CHECK(m.due(31.1, true) == none);  // the game says stop
    m.order({false, 1}, 31.2), CHECK((m.due(31.2, true) == Force{false, 1}));
}

void test_ports() {
    Pads pads(made_up(usual));
    auto first = std::make_shared<Fake>("A", "other", "usb", "1");
    auto second = std::make_shared<Fake>("B", "other", "usb", "2");
    auto third = std::make_shared<Fake>("C", "other", "usb", "3");
    pads.add(first), pads.add(second), pads.add(third);
    first->send({0, {}, {150, 110}, 0, 0});
    CHECK(pads.read(0).sticks[2] == 128); // trembling does not take a place
    second->send({button::cross, {}, {}, 0, 0});
    SAME(pads.read(0).buttons, button::cross);
    CHECK(!pads.read(1).connected);
    first->send({button::start, {}, {}, 0, 0});
    SAME(pads.read(1).buttons, button::start);
    third->send({button::square, {}, {}, 0, 0});
    SAME(pads.read(0).buttons, button::cross);
    SAME(pads.read(1).buttons, button::start);
    second->leave();
    SAME(pads.read(0).buttons, button::square);
    SAME(pads.read(1).buttons, button::start); // player 2 does not become player 1
}

void test_pads() {
    bool focus = true;
    std::set<std::uint8_t> down;
    Pads::Options options;
    options.search = false;
    options.focused = [&focus] { return focus; };
    options.key_down = [&down](std::uint8_t k) { return down.contains(k); };
    Pads pads(options);
    CHECK(pads.read(0).connected && !pads.read(1).connected && !pads.read(2).connected);
    CHECK(pads.names() == std::vector<std::string>{"keyboard, port 1"});
    pads.rumble(0, true, 1), pads.rumble(7, true, 1); // nobody there

    down = {'W', 'D', 'K', '1'};
    auto pad = pads.read(0);
    SAME(pad.sticks[2], 255), SAME(pad.sticks[3], 0), SAME(pad.buttons, 0x4100), SAME(pad.pressure[6], 255), SAME(pad.pressure[10], 255);
    down.insert(0x12); // Alt
    SAME(pads.read(0).buttons, 0), SAME(pads.read(0).sticks[2], 128);
    // Alt+Enter: letting Alt go first is no Start. A key from before goes on.
    down = {'W'}, CHECK(pads.read(0).sticks[3] == 0);
    down = {'W', 0x12, 0x0D}, SAME(pads.read(0).buttons, 0), SAME(pads.read(0).sticks[3], 128);
    down = {'W', 0x0D}, SAME(pads.read(0).buttons, 0), SAME(pads.read(0).sticks[3], 0);
    down = {}, (void)pads.read(0);
    down = {0x0D}, SAME(pads.read(0).buttons, 0x0008);
    down = {'W', 'S', 'A', 0xA0};
    SAME(pads.read(0).sticks[2], 64), SAME(pads.read(0).sticks[3], 128); // both directions are none; slowly
    down.clear();

    const auto sense = std::make_shared<Fake>("DualSense", "dualsense", "usb", "1"), xbox = std::make_shared<Fake>("Xbox controller", "xbox", "other", "1");
    pads.add(xbox), pads.add(sense);
    CHECK((pads.names() == std::vector<std::string>{"Xbox controller, press a button", "DualSense, press a button", "keyboard, port 1"}));
    Physical c;
    c.buttons = button::circle, c.left = {128, 40};
    sense->send(c);
    SAME(pads.read(0).buttons, 0x2000), SAME(pads.read(0).sticks[3], 40), CHECK(!pads.read(1).connected);
    CHECK((pads.names() == std::vector<std::string>{"Xbox controller, press a button", "DualSense, port 1", "keyboard, port 1"}));
    down = {'K', 'S'}; // the keyboard is there as well; the stick that is tilted further counts
    SAME(pads.read(0).buttons, 0x6000), SAME(pads.read(0).sticks[3], 255);
    down.clear();
    xbox->send(c);
    CHECK(pads.read(1).connected), SAME(pads.read(1).buttons, 0x2000);

    pads.rumble(0, true, 9);
    CHECK((sense->force_due(true) == Force{true, 9})), CHECK(!xbox->force_due(true));
    pads.rumble(1, false, 8);
    CHECK((xbox->force_due(true) == Force{false, 8}));
    CHECK((sense->force_due(false) == Force{}));

    down = {'K'}, focus = false;
    CHECK(pads.read(0).connected && pads.read(1).connected), SAME(pads.read(0).buttons, 0), SAME(pads.read(0).sticks[3], 128);
    down.clear(), focus = true;

    sense->leave();
    CHECK(pads.read(0).connected), SAME(pads.read(0).buttons, 0), SAME(pads.read(1).buttons, 0x2000);
    const auto again = std::make_shared<Fake>("DualSense", "dualsense", "usb", "1");
    pads.add(again), again->send(c);
    SAME(pads.read(0).buttons, 0x2000), CHECK((pads.names() == std::vector<std::string>{"Xbox controller, port 2", "DualSense, port 1", "keyboard, port 1"}));

    Settings settings;
    settings.controllers_in_background = true;
    options.settings = &settings, focus = false, down = {'K'};
    Pads behind(options);
    behind.add(again);
    SAME(behind.read(0).buttons, 0x2000); // the controller, not the keyboard
}

void test_keys() {
    unsigned named = 0;
    for (int k = 0; k < 256; ++k)
        if (const auto name = name_of_key(static_cast<std::uint8_t>(k)); name != "?") ++named, CHECK(key_of(name) == static_cast<std::uint8_t>(k));
    CHECK(named > 90), CHECK(key_of("leftshift") == key_of("LeftShift")), CHECK(!key_of("")), CHECK(!key_of("?")), CHECK(!key_of("AB"));
    // No key of the usual ones does two things, and each button has one.
    const KeyMap keys;
    std::set<std::uint8_t> used;
    for (std::size_t i = 0; i < action_count; ++i) {
        CHECK(!keys[static_cast<Action>(i)].empty());
        for (const auto k : keys[static_cast<Action>(i)]) CHECK(used.insert(k).second);
    }
    // Every button by its key.
    for (std::size_t i = 0; i < 16; ++i) {
        const auto key = keys[static_cast<Action>(i)][0];
        const auto c = read_keyboard(keys, [key](std::uint8_t k) { return k == key; });
        constexpr std::uint16_t wanted[]{0x4000, 0x2000, 0x8000, 0x1000, 0x10, 0x40, 0x80, 0x20, 0x400, 0x800, 0x100, 0x200, 0x2, 0x4, 0x8, 0x1};
        SAME(c.buttons, wanted[i]);
    }
    constexpr std::uint8_t arrows[]{0x26, 0x28, 0x25, 0x27};
    constexpr Stick there[]{{128, 0}, {128, 255}, {0, 128}, {255, 128}};
    for (std::size_t i = 0; i < 4; ++i) CHECK(read_keyboard(keys, [&](std::uint8_t k) { return k == arrows[i]; }).right == there[i]);
}

} // namespace

int main() {
    test_reports();
    test_rumble_reports();
    test_paths();
    test_served();
    test_sticks();
    test_xinput_buttons();
    test_motors();
    test_ports();
    test_pads();
    test_keys();
    return result("pads");
}
