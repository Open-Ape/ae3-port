// Made-up reports only. No keys, devices or windows.
#include "check.h"
#include "settings.h"
#include "sony.h"
#include "fake_pad.h"
#include "controllers_list.h"
#include "switch2.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>
#include <thread>

using namespace platform;
using namespace platform::button;

namespace {

void layout() {
    Settings s;
    s.controller[Action::cross] = circle;
    s.controller[Action::circle] = cross;
    s.controller[Action::r1] = gl | touchpad;
    const Physical p{cross | gl, {130, 4}, {127, 255}, 0, 0};
    CHECK(shape(p, s.controller, s) == Controls{circle | r1, p.right, p.left, 0, 0});

    s.swap_sticks = true;
    CHECK(shape(p, s.controller, s) == Controls{circle | r1, p.left, p.right, 0, 0});
    for (const auto action : {Action::cross, Action::circle, Action::up, Action::down, Action::left, Action::right, Action::start}) {
        auto layout = s.controller;
        layout[action] = 0;
        CHECK(!problem_of(layout).empty());
    }
    s.controller[Action::square] = 0;
    CHECK(problem_of(s.controller).empty());

    s.trigger = 40;
    s.controller[Action::r2] = l2 | gl;
    s.controller[Action::l2] = r2;
    CHECK(shape({l2 | r2, {}, {}, 39, 40}, s.controller, s) == Controls{l2, {}, {}, 40, 0});
    CHECK(shape({gl, {}, {}, 128, 0}, s.controller, s) == Controls{r1 | r2, {}, {}, 0, 255});
    s.trigger = 1;
    CHECK(shape({0, {}, {}, 1, 2}, s.controller, s) == Controls{l2 | r2, {}, {}, 2, 1});

    s.dpad_stick = "left";
    const Physical diagonal{down | right, {64, 46}, {255, 128}, 0, 0};
    CHECK(shape(diagonal, s.controller, s) == Controls{up | left, {255, 128}, {255, 255}, 0, 0});
    s.dpad_stick = "right";
    CHECK(shape(diagonal, s.controller, s) == Controls{right, {255, 255}, {64, 46}, 0, 0});
    CHECK(shape({left | right, {}, {}, 0, 0}, s.controller, s) == Controls{});
}

// What the game makes of the bytes: func_00517788.
double felt(Stick s) {
    const double x = (s.x - 128) / 120., y = (s.y - 128) / 120., length = std::hypot(x, y);
    if (length * length < 0.140625) return 0;
    const auto part = [&](double v) { return std::clamp(v * (length - 0.375) / (length * 0.625), -1., 1.); };
    return std::hypot(part(x), part(y));
}

void response() {
    Settings usual, direct;
    direct.stick = "direct";
    SAME(dead_zone(usual), 45);
    SAME(dead_zone(direct), 10); // the drivers' place of rest: without it an untouched stick would move the hero
    const auto position = [](int x, int y) { return Stick{static_cast<std::uint8_t>(128 + x), static_cast<std::uint8_t>(128 + y)}; };
    const auto radius = [](Stick s) { return std::hypot(s.x - 128, s.y - 128); };
    const auto answer = [&](Stick s) { return respond({0, s, s, 0, 0}, direct).left; };
    const Controls any{cross, {1, 2}, {3, 4}, 5, 6};
    CHECK(respond(any, usual) == any);
    for (int x = -128; x <= 127; ++x) {
        for (int y = -128; y <= 127; ++y) {
            const auto point = position(x, y);
            // The menu shows what the game gets.
            Reading reading;
            const double lx = x / (x < 0 ? 128. : 127.), ly = y / (y < 0 ? 128. : 127.);
            reading.sticks(lx, ly, 0, 0, 0.08);
            CHECK(reading.now.left == point);
            const auto original = reading.controls(usual.controller, usual), mine = reading.controls(direct.controller, direct);
            CHECK(original.left == shape_stick(lx, ly, 0.08) && mine == original);
            CHECK(stick_response(point, usual) == original.left && stick_response(point, direct) == respond(mine, direct).left);
            CHECK(std::hypot(lx, ly) > 0.08 || stick_response(point, direct) == Stick{});

            const auto result = answer(point);
            if (!x && !y) {
                CHECK(result == Stick{});
                continue;
            }
            // The longer part tells how far the stick is tilted. The game feels just that, from the first step to the end, in the same direction.
            const double tilt = std::min(1., std::max(std::abs(x), std::abs(y)) / 120.), distance = radius(result);
            CHECK(distance > 45 && distance <= 120);
            CHECK(std::abs(felt(result) - tilt) < 0.02);
            CHECK(x * (result.x - 128) + y * (result.y - 128) > 0);
            CHECK(std::abs(x * (result.y - 128) - y * (result.x - 128)) <= 1.5 * radius(point));
            const auto steps = std::gcd(x, y);
            CHECK(distance >= radius(answer(position(x - x / steps, y - y / steps))));
        }
    }
    CHECK(answer({129, 128}) == Stick{174, 128});
    CHECK(answer({255, 128}) == Stick{248, 128});
    CHECK(answer({255, 0}) == Stick{212, 43}); // a corner lies on the circle

    // Real sticks tremble around their middle, and a full tilt has to be a full tilt in every direction, for all drivers.
    for (int x = -8; x <= 8; ++x)
        for (int y = -8; y <= 8; ++y) {
            if (std::hypot(x, y) > 8) continue;
            const auto byte = [](int v) { return static_cast<std::uint8_t>(128 + v); };
            const std::array<std::uint8_t, 64> report{1, byte(x), byte(y), byte(x), byte(y), 0, 0, 0, 8};
            const auto still = respond(sony::read_report(sony::Model::dualsense, sony::Link::usb, report).value().controls(direct.controller, direct), direct);
            CHECK(still == Controls{});
        }
    for (int degree = 0; degree < 360; ++degree) {
        const double a = degree * std::numbers::pi / 180;
        for (const double rest : {0.065, 0.08}) {
            Reading full;
            full.sticks(std::cos(a), std::sin(a), 0, 0, rest);
            CHECK(std::abs(felt(respond(full.controls(direct.controller, direct), direct).left) - 1) < 0.02);
        }
    }

    // Half a tilt stays half a tilt where one takes a place or stands for a directional button.
    direct.dpad_stick = "left";
    CHECK(respond(shape({0, {}, {191, 128}, 0, 0}, direct.controller, direct), direct) == Controls{});
    CHECK(respond(shape({down, {}, {192, 128}, 0, 0}, direct.controller, direct), direct) == Controls{right, {}, {128, 248}, 0, 0});
    direct.dpad_stick = "none";
    Pads pads(made_up(direct));
    auto pad = std::make_shared<Fake>("A", "other", "usb", "1");
    pads.add(pad);
    pad->send({0, {}, {191, 128}, 0, 0});
    SAME(pads.read(0).sticks[2], 128);
    pad->send({0, {}, {192, 128}, 0, 0});
    SAME(pads.read(0).sticks[2], 128 + 85);
}

void extras() {
    using namespace sony;
    for (const auto model : {Model::dualsense, Model::dualshock4}) {
        std::array<std::uint8_t, 64> bytes{1, 128, 127, 129, 128};
        const unsigned at = model == Model::dualsense ? 8 : 5;
        bytes[at] = 8;
        bytes[at + 2] = 7;
        bytes[at == 8 ? 5 : 8] = 9;
        auto report = read_report(model, Link::usb, bytes).value();
        SAME(report.now.buttons, touchpad | home | (at == 8 ? mute : 0));
        CHECK(report.now.left == Stick{128, 127});
        SAME(report.now.l2, 9);
        Settings s;
        CHECK(report.controls(s.controller, s) == Controls{});
        s.trigger = 9;
        s.controller[Action::start] = touchpad;
        SAME(report.controls(s.controller, s).buttons, start | l2);
    }
    std::array<std::uint8_t, 64> pro{5};
    pro[6] = 0x50;
    pro[8] = 3;
    SAME(switch2::read(pro, {})->now.buttons, home | c | gl | gr);
}

void models() {
    Settings s;
    s.controller[Action::cross] = circle;
    for (const auto model : {"dualshock4", "dualsense", "switch2", "xbox", "other"}) {
        s.model_buttons[model][Action::circle] = cross;
        auto options = made_up(s);
        options.key_down = [](std::uint8_t code) { return code == 'Z'; };
        Pads pads(options);
        auto device = std::make_shared<Fake>(model, model, "other", device_token(L"usb#port;01"));
        pads.add(device);
        device->send({cross | up | start, {}, {}, 0, 0});
        SAME(pads.read(0).buttons, circle | up | start);
        const auto list = pads.devices();
        SAME(list[0].now.buttons, cross | up | start); // fixed menu controls even if this layout changes
        CHECK(list[0].id.find_first_of("#;") == std::string::npos);
        CHECK(list[0].id != std::string(model) + ":" + device_token(L"usb#port;02"));
        CHECK(Settings::read("[controllers]\nplayer1 = " + list[0].id).player1 == list[0].id);
        s.keys[Action::cross] = {'Z'}; // live keyboard changes merge after the controller layout
        SAME(pads.read(0).buttons, circle | up | start | cross);
        s.keys = KeyMap{};
    }
}

void other_models() {
    // A layout for every controller may use what only some of them have.
    auto s = Settings::read("[controller]\ncross = touchpad\ncircle = cross\nstart = mute\n");
    CHECK(problem_of(s.controller).empty() && problem_of(s.controller, "dualsense").empty());
    for (const auto model : {"dualshock4", "switch2", "xbox", "other"}) CHECK(!problem_of(s.controller, model).empty());
    const auto pressed = [&](const char* model, std::uint32_t buttons) {
        Pads pads(made_up(s));
        auto pad = std::make_shared<Fake>(model, model, "other", "1");
        pads.add(pad);
        pad->send({buttons, {}, {}, 0, 0});
        return pads.read(0).buttons;
    };
    SAME(pressed("dualsense", touchpad | mute), cross | start);
    SAME(pressed("dualsense", cross | start), circle);
    for (const auto model : {"dualshock4", "switch2", "xbox", "other"}) { // nobody is locked out of the game's menus, and no button does two things
        SAME(pressed(model, cross), cross);
        SAME(pressed(model, circle | start), circle | start);
    }
    s = Settings::read("[controller]\ncross = touchpad cross\nr1 = gl\n"); // this one can be used with all of them
    SAME(pressed("dualshock4", touchpad), cross);
    SAME(pressed("switch2", cross | gl), cross | r1);
    SAME(pressed("xbox", cross | r1), cross);
}

// Fields of the game and reports at any time between them, by one made-up clock.
struct Evening {
    Settings settings;
    double now = 1, next = 1;
    Pads pads;

    Evening() : pads([this] {
        auto options = made_up(settings);
        options.clock = [this] { return now; };
        return options;
    }()) {}
    std::shared_ptr<Fake> plug(const char* model, const char* connection, const char* number, bool program = false) {
        auto pad = std::make_shared<Fake>(model, model, connection, number);
        pad->set_made_up(program);
        pads.add(pad);
        pad->send({}, now);
        return pad;
    }
    void wait(double duration) { until(now + duration); }
    void until(double when) {
        for (; next <= when; next += 1 / 60.) now = next, (void)pads.read_both();
        now = when;
    }
    void tap(std::initializer_list<std::shared_ptr<Fake>> who, std::uint32_t buttons, double hold = 0.1) {
        for (const auto& pad : who) pad->send({buttons, {}, {}, 0, 0}, now);
        wait(hold);
        for (const auto& pad : who) pad->send({}, now);
        wait(0.1);
    }
    unsigned place(const std::shared_ptr<Fake>& pad) const {
        const auto list = pads.devices();
        const auto at = std::ranges::find_if(list, [&](const Device& d) { return d.id == pad->id && d.connection == pad->connection; });
        return at == list.end() ? 9 : at->player;
    }
};

void two_players() {
    for (const auto model : {"xbox", "dualsense"}) { // two of the same model, and two different ones
        Evening e;
        auto one = e.plug("dualsense", "usb", "1"), two = e.plug(model, "other", "2");
        e.wait(60); // they lie still
        SAME(e.place(one), 0), SAME(e.place(two), 0);
        e.tap({one, two}, start); // both begin in the same moment
        SAME(e.place(one), 1), SAME(e.place(two), 2);
        for (int i = 0; i < 100; ++i) { // and go on like that: a race, a quiz
            const Physical same{i & 1 ? std::uint32_t{cross | right} : circle, {}, {static_cast<std::uint8_t>(i & 2 ? 255 : 0), 128}, 0, 255};
            one->send(same, e.now), two->send(same, e.now);
            for (int field = 0; field < 20; ++field) {
                e.wait(1 / 60.);
                const auto both = e.pads.read_both();
                CHECK(both[1].connected && both[0].buttons == both[1].buttons && both[1].buttons);
            }
        }
        CHECK(e.pads.devices()[0].same_as.empty() && e.pads.devices()[1].same_as.empty());
    }
    Evening e;
    auto one = e.plug("switch2", "usb", "1");
    one->send({cross, {}, {}, 0, 0}, e.now);
    e.wait(1);
    auto two = e.plug("switch2", "usb", "2"); // plugged in while the other one is held
    e.wait(1);
    SAME(e.place(one), 1), SAME(e.place(two), 0);
    e.tap({two}, cross);
    SAME(e.place(two), 2);
    CHECK(e.pads.read(0).buttons == cross);
    one->fall_silent(); // out of reach for a moment. The hero stops, and nobody else gets the place
    CHECK(e.pads.read(0).connected && !e.pads.read(0).buttons);
    SAME(e.place(one), 1);
    one->send({cross, {}, {}, 0, 0}, e.now);
    CHECK(e.pads.read(0).buttons == cross);
    one->leave(); // out of battery. Player 2 stays player 2
    e.wait(5), e.tap({two}, cross);
    SAME(e.place(two), 2);
    auto back = e.plug("switch2", "usb", "1");
    e.wait(1);
    SAME(e.place(back), 0);
    e.tap({two, back}, start);
    SAME(e.place(back), 1), SAME(e.place(two), 2);

    // Cheap copies of a controller can all have the same address by cable. They are still two.
    Evening cheap;
    auto first = cheap.plug("dualshock4", "usb", "7"), second = cheap.plug("dualshock4", "usb", "7");
    cheap.tap({first, second}, cross);
    SAME(cheap.pads.devices()[0].player, 1), SAME(cheap.pads.devices()[1].player, 2);
    cheap.settings.player1 = cheap.settings.player2 = first->id;
    cheap.wait(1);
    SAME(cheap.pads.devices()[0].player, 1), SAME(cheap.pads.devices()[1].player, 2);
}

// What the menu and the file say about the two places
void choices() {
    Evening e;
    auto sony = e.plug("dualsense", "usb", "1"), pro = e.plug("switch2", "usb", "2"), third = e.plug("xbox", "other", "3");
    e.settings.player2 = sony->id;
    CHECK(e.pads.read(1).connected); // the chosen one counts before it is touched
    SAME(e.place(sony), 2);
    e.tap({pro}, cross);
    SAME(e.place(pro), 1);
    e.pads.rumble(1, true, 200);
    CHECK((sony->force_due(true) == Force{true, 200}));
    e.settings.player1 = sony->id, e.settings.player2 = pro->id; // they change places
    e.wait(0.02);
    SAME(e.place(sony), 1), SAME(e.place(pro), 2);
    CHECK(sony->force_due(true) == Force{}); // that was for the other player
    e.settings.player2 = "none";
    e.tap({pro, third}, cross);
    CHECK(!e.pads.read(1).connected);
    SAME(e.place(pro), 0), SAME(e.place(third), 0);

    // While the chosen one is away, whoever begins plays in its place. When it comes back, the other one plays on in the free place.
    sony->leave();
    e.tap({third}, cross);
    SAME(e.place(third), 1);
    e.settings.player2 = "automatic";
    third->send({r1, {}, {}, 0, 0}, e.now);
    auto back = e.plug("dualsense", "usb", "1");
    CHECK(e.pads.read(0).connected && e.pads.read(1).buttons == r1);
    SAME(e.place(back), 1), SAME(e.place(third), 2);
    e.settings.player1 = "none";
    e.tap({back}, cross);
    SAME(e.place(back), 0);
    CHECK(e.pads.read(0).connected); // the keyboard is always there
}

// The menu and the launcher ask for the list from other threads, while the drivers' threads bring and take controllers.
void threads() {
    Settings settings;
    Pads pads(made_up(settings));
    std::atomic<bool> stop = false;
    std::atomic<unsigned> wrong = 0, lists = 0;
    std::vector<std::jthread> all;
    for (int i = 0; i < 2; ++i)
        all.emplace_back([&] {
            while (!stop) {
                const auto list = pads.devices();
                for (const unsigned player : {1u, 2u}) wrong += std::ranges::count(list, player, &Device::player) > 1;
                for (const auto& d : list) wrong += !d.same_as.empty() && d.player;
                wrong += pads.names().empty();
                ++lists;
            }
        });
    for (int i = 0; i < 2; ++i)
        all.emplace_back([&, i] {
            for (int n = 0; !stop && n < 400; ++n) {
                const auto address = std::to_string(i);
                auto usb = std::make_shared<Fake>("A", "dualsense", "usb", address), radio = std::make_shared<Fake>("A", "dualsense", "bluetooth", address);
                for (const auto& pad : {usb, radio}) pads.add(pad), pad->send({cross, {}, {}, 0, 0}), std::this_thread::yield();
                (void)radio->force_due(true);
                usb->fall_silent(), radio->leave(), usb->leave();
            }
        });
    for (int i = 0; i < 3000 || lists < 100; ++i) (void)pads.read_both(), pads.rumble(i & 1, true, static_cast<std::uint8_t>(i));
    stop = true;
    all.clear();
    SAME(wrong.load(), 0);
}

// Steam or DS4Windows shows a controller a second time.
void copies() {
    for (const double late : {0., 0.004, 0.02, 0.045, 0.095}) { // the controller itself has its place with the first press, whatever its copy does
        Evening e;
        auto sony = e.plug("dualsense", "usb", "1"), copy = e.plug("xbox", "other", "1", true);
        e.wait(1);
        const double pressed = e.now;
        sony->send({cross, {}, {}, 0, 0}, pressed);
        if (!late) copy->send({cross, {}, {}, 0, 0}, pressed);
        e.wait(1 / 60.);
        SAME(e.place(sony), 1);
        e.until(pressed + late);
        copy->send({cross, {}, {}, 0, 0}, pressed + late);
        e.wait(1);
        SAME(e.place(copy), 0);

        // A copy that appears while the button is held has not pressed it. The same after a gap by radio.
        auto newer = std::make_shared<Fake>("Copy", "xbox", "other", "2");
        newer->set_made_up(true);
        e.pads.add(newer);
        for (int i = 0; i < 2; ++i) {
            newer->send({cross, {}, {}, 0, 0}, e.now);
            e.wait(1);
            SAME(e.place(newer), 0);
            newer->fall_silent();
        }

        // Each program has its own idea of how far a trigger has to be pulled. A slow pull is no press of the copy.
        sony->send({}, e.now), copy->send({}, e.now);
        e.wait(1);
        sony->send({l2, {}, {}, 40, 0}, e.now);
        e.wait(0.3);
        copy->send({l2, {}, {}, 40, 0}, e.now);
        e.wait(1);
        SAME(e.place(sony), 1), SAME(e.place(copy), 0);
    }

    Evening e;
    auto sony = e.plug("dualsense", "usb", "1"), copy = e.plug("xbox", "other", "1", true);
    std::mt19937 dice(3);
    const auto random = [&](double low, double high) { return low + (high - low) * static_cast<double>(dice()) / static_cast<double>(dice.max()); };
    struct Said {
        double when;
        Fake* pad;
        Physical report;
    };
    std::vector<Said> all;
    for (double when = 2; when < 1800;) { // half an hour of play
        Physical p{1u << dice() % 16, {}, {static_cast<std::uint8_t>(dice()), static_cast<std::uint8_t>(dice())}, static_cast<std::uint8_t>(dice()), 0};
        p.buttons &= ~std::uint32_t{l2 | r2}; // these come from the triggers, and another program can have another threshold
        const double hold = dice() % 4 ? random(0.05, 0.4) : random(0.004, 0.03), late = std::min(hold, random(0, 0.08));
        all.push_back({when, sony.get(), p});
        if (dice() % 2) p.buttons = p.buttons << 1 & 0xffff & ~std::uint32_t{l2 | r2}; // the other program changes the buttons
        all.push_back({when + late, copy.get(), p});
        all.push_back({when + hold, sony.get(), {}});
        all.push_back({when + hold + late, copy.get(), {}});
        when += hold + late + random(0.01, 1);
    }
    for (const auto& said : all) {
        e.until(said.when);
        said.pad->send(said.report, said.when);
        CHECK(e.place(copy) == 0);
    }
    SAME(e.place(sony), 1);
    CHECK(e.pads.devices()[1].same_as.empty()); // both are in the list, and a player can choose either

    // Somebody else joins. His controller could be made up as well: a friend far away, or an Xbox controller that XInput cannot tell from the copy.
    auto guest = e.plug("xbox", "other", "2", true);
    e.wait(1);
    for (const auto& pad : {sony, copy, guest}) pad->send({start, {}, {}, 0, 0}, e.now); // this could be a second copy
    e.wait(0.1);
    for (const auto& pad : {sony, copy, guest}) pad->send({}, e.now);
    e.wait(0.5);
    SAME(e.place(guest), 0);
    sony->send({start, {}, {}, 0, 0}, e.now);
    e.wait(0.105);
    e.tap({guest}, start); // a little later than the other player is a press of his own
    SAME(e.place(guest), 2);
    for (int i = 0; i < 50; ++i) { // from now on nothing takes the place away
        e.tap({sony, copy, guest}, i & 1 ? cross : start);
        SAME(e.place(guest), 2), SAME(e.place(sony), 1), SAME(e.place(copy), 0);
    }

    // A third one pressed something while there was no place. Later a place gets free, and nobody touches the third one.
    auto third = e.plug("xbox", "other", "3", true);
    e.tap({third}, start);
    SAME(e.place(third), 0);
    e.wait(1);
    guest->leave();
    e.wait(1);
    SAME(e.place(third), 0);
    e.tap({third}, start);
    SAME(e.place(third), 2);

    // The copy was there first, because the controller itself took longer by radio.
    Evening late;
    auto early = late.plug("xbox", "other", "1", true);
    late.tap({early}, cross);
    SAME(late.place(early), 1);
    auto itself = late.plug("dualsense", "bluetooth", "1");
    for (int i = 0; i < 50; ++i) {
        itself->send({circle, {}, {}, 0, 0}, late.now);
        late.wait(0.008);
        late.tap({early}, circle);
        itself->send({}, late.now);
        late.wait(0.1);
        SAME(late.place(early), 1), SAME(late.place(itself), 0);
    }
    itself->send({touchpad, {}, {}, 0, 0}, late.now); // for the port's menu. The copy cannot show it
    late.wait(0.3);
    SAME(late.place(itself), 0);
    itself->send({}, late.now);
    late.tap({itself}, start); // it is somebody else's after all
    SAME(late.place(itself), 2);

    // The menu decides over everything: the copy for player 1 and the controller for nobody.
    late.settings.player1 = itself->id, late.settings.player2 = "none";
    late.tap({early, itself}, cross);
    SAME(late.place(itself), 1), SAME(late.place(early), 0);
    late.settings.player1 = early->id;
    late.wait(0.1);
    SAME(late.place(early), 1), SAME(late.place(itself), 0);

    // Without another kind of controller beside it there is nothing to compare: the first touch counts, also that of a stick.
    Evening alone;
    auto one = alone.plug("xbox", "other", "1", true), two = alone.plug("xbox", "other", "2", true);
    for (const auto& pad : {one, two}) pad->send({0, {}, {0, 128}, 0, 0}, alone.now);
    alone.wait(1 / 60.);
    SAME(alone.place(one), 1), SAME(alone.place(two), 2);
}

// A Sony controller by radio that gets a cable.
void two_connections() {
    Evening e;
    auto radio = e.plug("dualsense", "bluetooth", "5");
    e.settings.player2 = radio->id;
    const Physical run{cross, {}, {255, 128}, 0, 0};
    radio->send(run, e.now);
    e.wait(0.1);
    SAME(e.place(radio), 2);
    auto cable = e.plug("dualsense", "usb", "5");
    CHECK(cable->id == radio->id); // so the choice stays right
    cable->send(run, e.now);
    e.wait(0.1);
    const auto list = e.pads.devices();
    CHECK(list[0].same_as.empty() && list[0].player == 2 && list[1].same_as == radio->id && !list[1].player);
    CHECK(!e.pads.read(0).buttons);
    (void)radio->force_due(true), (void)cable->force_due(true);
    e.pads.rumble(1, true, 9);
    CHECK((radio->force_due(true) == Force{true, 9}) && !cable->force_due(true)); // its motors get one order, not two

    // One connection stays open and says nothing any more. Then it goes. The hero runs on without a stop.
    radio->fall_silent();
    CHECK(e.pads.read(1).buttons == cross && e.place(cable) == 2);
    const auto changed = e.pads.devices(); // the one that is used comes first: the menu looks for the ID
    CHECK(changed[0].connection == "usb" && changed[0].same_as.empty() && changed[1].same_as == radio->id && !changed[1].player);
    radio->send(run, e.now);
    CHECK(e.pads.read(1).buttons == cross && e.place(cable) == 2);
    radio->leave();
    for (const auto& choice : {std::string("automatic"), radio->id}) {
        e.settings.player2 = choice;
        auto again = e.plug("dualsense", "bluetooth", "5");
        again->send(run, e.now);
        CHECK(e.pads.read(1).buttons == cross && e.place(cable) == 2);
        cable->leave();
        CHECK(e.pads.read(1).buttons == cross && e.place(again) == 2);
        cable = again;
    }
}

void motors() {
    Settings settings;
    Pads pads(made_up(settings));
    auto pad = std::make_shared<Fake>("Pro", "switch2", "usb", "a");
    pads.add(pad);
    settings.player1 = pad->id;
    (void)pads.read_both();
    settings.rumble = 50;
    pads.rumble(0, true, 201);
    const auto half = pad->force_due(true).value();
    SAME(half.small, 128);
    SAME(half.large, 101);
    SAME(sony::rumble_report(sony::Model::dualsense, sony::Link::usb, half, 0, false)[3], 128);
    CHECK(switch2::rumble(half, 0) != switch2::rumble({true, 101}, 0));
    settings.rumble = 0;
    pads.rumble(0, true, 255);
    CHECK(pad->force_due(true) == Force{});
}

void listing() {
    CHECK(controllers_json({}) == R"({"controllers":[]})");
    std::array<Device, 1> list;
    list[0] = {"pad:1", "A\"B\\C\n\x01", "other", "usb", 1, "", {touchpad | cross, {3, 255}, {128, 0}, 2, 254}};
    CHECK(controllers_json(list) ==
          R"({"controllers":[{"id":"pad:1","name":"A\"B\\C\u000a\u0001","model":"other","connection":"usb",)"
          R"("same_as":"","buttons":["cross","touchpad"],"left":[128,0],"right":[3,255],"l2":2,"r2":254}]})");

    // A complete tap between list reports is still evidence, never a held button.
    Evening e;
    auto pro = e.plug("switch2", "usb", "1"), xbox = e.plug("xbox", "other", "1");
    xbox->set_made_up(true, true);
    const auto neutral = e.pads.devices();
    pro->send({circle, {}, {}}, 1.007);
    pro->send({}, 1.012);
    const auto released = e.pads.devices();
    CHECK(released != neutral);
    const auto line = controllers_json(released);
    CHECK(line.find(R"("circle_down_ms":1007)") != line.npos);
    CHECK(line.find(R"("buttons":["circle"])") == line.npos);
    xbox->send({cross, {}, {}}, 1.034);
    const auto copy = controllers_json(e.pads.devices());
    CHECK(copy.find(R"("cross_down_ms":1034)") != copy.npos);
    CHECK(copy.find(R"("steam":true)") != copy.npos);
}

} // namespace

int main() {
    layout();
    response();
    extras();
    models();
    other_models();
    two_players();
    choices();
    copies();
    two_connections();
    threads();
    motors();
    listing();
    return result("input");
}
