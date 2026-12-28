// Synthetic USB reports. No controller, disc or recorded input needed.
#include "check.h"
#include "settings.h"

#include "polled_controllers.h"
#include "fake_pad.h"
#include "switch2_setup.h"

#include <algorithm>
#include <array>
#include <deque>
#include <utility>
#include <vector>

using namespace platform;

namespace {

const Settings usual;

using Report = std::array<std::uint8_t, 64>;

Report resting() {
    Report bytes{5};
    bytes[13] = bytes[16] = 0x80;
    bytes[12] = bytes[15] = 0x08;
    return bytes;
}

// The controller's side of the bulk interface
struct Pipe {
    std::deque<std::vector<std::uint8_t>> replies;
    std::vector<int> asked; // the groups of the commands
    int known = 4;          // so many questions about the calibration are answered, the others never
    bool late = false;      // the first answer comes, but not in time. Then it lies in the pipe before the next one
    bool deaf = false;      // no answer to anything

    bool write(std::span<std::uint8_t> packet) {
        asked.push_back(packet[0]);
        if (deaf) return true;
        std::vector<std::uint8_t> reply{packet[0], 1, 0, packet[3], 0, 0, 0, 0};
        if (packet[0] == 2) {
            if (std::ranges::count(asked, 2) > known) return true;
            reply.resize(80);
            if (packet[14] != 0x1f) { // from the factory: centre 0x700 for the left stick and 0x900 for the right one, 0x400 to each side. No values of the user
                const std::uint8_t high = packet[12] == 0xc0 ? 9 : 7;
                std::ranges::copy(std::array<std::uint8_t, 9>{0, high, static_cast<std::uint8_t>(high << 4), 0, 4, 0x40, 0, 4, 0x40}, reply.begin() + 56);
            }
        }
        replies.push_back(std::move(reply));
        return true;
    }
    std::size_t read(std::span<std::uint8_t> bytes) {
        if (replies.empty() || (asked.size() == 1 && std::exchange(late, false))) return 0;
        const auto reply = std::move(replies.front());
        replies.pop_front();
        std::ranges::copy(reply, bytes.begin());
        return reply.size();
    }
};

void test_setup() {
    const auto exact = [](const switch2::Calibration& c, int centre) { return c.centre.x == centre && c.centre.y == centre && c.positive.x == 0x400 && c.negative.y == 0x400; };
    const auto middle = [](const switch2::Calibration& c) { return c.centre.x == 2048 && c.centre.y == 2048 && c.positive.x == 2048 && c.negative.y == 2048; };
    const std::vector<int> whole{2, 2, 2, 2, 7, 12, 17, 10, 12, 1, 1, 8, 3, 3};

    for (const bool again : {false, true}) { // One that answers everything. An old answer still lies in the pipe.
        Pipe pipe;
        pipe.replies.push_back({3, 1, 0, 13, 0, 0, 0, 0});
        switch2::Sticks sticks;
        CHECK(switch2::start(pipe, sticks, again));
        CHECK(pipe.replies.empty() && pipe.asked == whole);
        CHECK(exact(sticks.left, 0x700) && exact(sticks.right, 0x900));
    }
    { // An answer is late. The first search gives up, so that no stick gets the values of the other one, and the second search has them all.
        Pipe pipe;
        pipe.late = true;
        switch2::Sticks first, second;
        CHECK(!switch2::start(pipe, first, false));
        CHECK(pipe.asked.size() == 1 && pipe.replies.size() == 1);
        pipe.asked.clear();
        CHECK(switch2::start(pipe, second, true));
        CHECK(pipe.replies.empty() && pipe.asked == whole);
        CHECK(exact(second.left, 0x700) && exact(second.right, 0x900));
    }
    { // Late again in the second search: it goes on without a calibration, and the late answer is not taken for one to something else.
        Pipe pipe;
        pipe.late = true;
        switch2::Sticks sticks;
        CHECK(switch2::start(pipe, sticks, true));
        CHECK(pipe.replies.empty() && middle(sticks.left) && middle(sticks.right));
    }
    for (const int known : {0, 1, 2, 3}) { // One that never answers all the questions about its calibration
        Pipe pipe;
        pipe.known = known;
        switch2::Sticks first, second;
        CHECK(!switch2::start(pipe, first, false));
        CHECK(pipe.asked == std::vector<int>(static_cast<std::size_t>(known) + 1, 2)); // nothing more is asked behind a missing answer
        pipe.asked.clear();
        CHECK(switch2::start(pipe, second, true)); // from now on it works, with the middle values for a stick that has told nothing
        CHECK(pipe.asked == std::vector<int>(whole.begin() + (3 - known), whole.end()));
        CHECK(known >= 1 ? exact(second.left, 0x700) : middle(second.left));
        CHECK(known >= 3 ? exact(second.right, 0x900) : middle(second.right));
    }
    { // One that answers nothing at all, and one that never stops: no controller, however often it is tried
        Pipe pipe;
        pipe.deaf = true;
        switch2::Sticks sticks;
        CHECK(!switch2::start(pipe, sticks, false) && !switch2::start(pipe, sticks, true));
        CHECK((pipe.asked == std::vector<int>{2, 2, 7}));
        pipe.asked.clear(), pipe.deaf = false;
        pipe.replies.assign(32, std::vector<std::uint8_t>(8));
        CHECK(!switch2::start(pipe, sticks, true) && pipe.asked.empty());
    }
}

void test_buttons() {
    auto bytes = resting();
    CHECK(switch2::read(bytes, {}) == Reading{});
    for (unsigned size = 0; size < bytes.size(); ++size)
        CHECK(!switch2::read(std::span(bytes).first(size), {}));
    bytes[0] = 1;
    CHECK(!switch2::read(bytes, {}));

    constexpr unsigned expected[]{
        0x8000, 0x1000, 0x4000, 0x2000, 0, 0, 0x0800, 0x0200,
        1, 8, 4, 2, button::home, 0, button::c, 0,
        0x40, 0x10, 0x20, 0x80, 0, 0, 0x0400, 0x0100,
        button::gr, button::gl, 0, 0, 0, 0, 0, 0,
    };
    for (unsigned i = 0; i < 32; ++i) {
        bytes = resting();
        bytes[5 + i / 8] = static_cast<std::uint8_t>(1u << (i % 8));
        auto state = switch2::read(bytes, {}).value().now;
        SAME(state.buttons, expected[i]);
        SAME(state.l2, i == 23 ? 255 : 0);
        SAME(state.r2, i == 7 ? 255 : 0);
    }
    bytes[5] = bytes[6] = bytes[7] = bytes[8] = 255;
    SAME(switch2::read(bytes, {})->controls(usual.controller, usual).buttons, 0xffff);
}

void test_sticks() {
    auto bytes = resting();
    bytes[11] = 80; // inside the dead zone
    CHECK(switch2::read(bytes, {})->usual_left == Stick{});
    bytes[11] = 0;
    bytes[12] = 0xf0;
    bytes[13] = 0xff;
    bytes[14] = 0xff;
    bytes[15] = 0x0f;
    bytes[16] = 0;
    CHECK(switch2::read(bytes, {})->usual_left == Stick{0, 0});
    CHECK(switch2::read(bytes, {})->usual_right == Stick{255, 255});

    // Different travel on each side. The centre is (0x734, 0x856).
    switch2::Calibration calibration;
    constexpr std::array<std::uint8_t, 9> data{0x34, 0x67, 0x85, 0, 4, 0x50, 0, 3, 0x60};
    calibration.load(data);
    SAME(calibration.centre.x, 0x734);
    SAME(calibration.centre.y, 0x856);
    CHECK(calibration.horizontal(calibration.centre.x) == 0 && calibration.vertical(calibration.centre.y) == 0);
    CHECK(calibration.horizontal(0xb34) == 1);
    CHECK(calibration.horizontal(0x434) == -1);
    CHECK(calibration.vertical(0xd56) == -1);
    CHECK(calibration.vertical(0x256) == 1);
    calibration.load(std::span(data).first(8));
    calibration.load(Report{});
    SAME(calibration.centre.x, 0x734);
}

void test_players() {
    Pads pads(made_up(usual));
    auto first = std::make_shared<Fake>("Pro", "switch2", "usb", "1");
    auto second = std::make_shared<Fake>("Pro", "switch2", "usb", "2");
    pads.add(first), pads.add(second);
    auto bytes = resting();
    first->publish(switch2::read(bytes, {}).value());
    CHECK(!pads.read(0).buttons && !pads.devices()[0].player);
    bytes[5] = 4; // B
    const auto action = switch2::read(bytes, {}).value();
    second->publish(action);
    SAME(pads.read(0).buttons, button::cross);
    first->publish(action);
    SAME(pads.read(1).buttons, button::cross);
    SAME(pads.devices()[1].player, 1);
    SAME(pads.devices()[0].player, 2);
    second->leave();
    auto third = std::make_shared<Fake>("Pro", "switch2", "usb", "3");
    pads.add(third);
    third->publish(action);
    SAME(pads.read(0).buttons, button::cross);
    SAME(pads.devices()[1].player, 1);
    SAME(pads.devices()[0].player, 2);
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
    test_setup();
    test_buttons();
    test_sticks();
    test_players();
    test_motors();
    CHECK(served_already({L"hid#vid_057e&pid_2069&mi_00"}, 0x057e, 0x2069));
    CHECK(!served_already({L"hid#vid_057e&pid_2009&mi_00"}, 0x057e, 0x2009));
    CHECK(!served_already({L"hid#vid_057e&pid_2069"}, 0x057e, 0x2069));
    return result("Switch 2 Pro Controller");
}
