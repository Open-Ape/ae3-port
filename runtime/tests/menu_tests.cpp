// The port's menu without a window: presses go in, words and settings come out. With a folder as the argument it also draws every page as a picture.
#include "check.h"
#include "mods/list.h"
#include "mods_tests.h"
#include "program/menu.h"
#include "platform/polled_controllers.h"
#include "platform/sony.h"
#include "platform/tests/fake_pad.h"
#include "png.h"
#include "window/presenter.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <random>
#include <set>

namespace {

using ae3::Menu;
using platform::Action;
using namespace platform::button;
using Keys = std::vector<std::uint8_t>;
using Way = std::vector<const char *>; // the lines to choose, one after the other

constexpr unsigned chosen_ink = 0x102035ff; // of the line that is chosen

// Of a line. Where there is room, what the button does in the game stands behind it.
std::string name_of(std::string_view words) { return std::string(words.substr(0, words.find(" · "))); }

// Somebody with a keyboard and a controller, and a clock that goes on by a hundredth of a second with every look
struct Player {
    Menu menu;
    double now = 1;
    platform::Device pad;
    std::set<std::uint8_t> keys;
    bool connected = true, focused = true;

    explicit Player(std::string model = "dualsense") { pad = {"pad", "Controller", std::move(model), "usb", 1, "", {}}; }
    void take(Menu::Input input = {})
    {
        input.now = now += 0.01;
        if (connected) input.devices.push_back(pad);
        if (!focused && connected) input.devices.back().now = {};
        input.key_down = [this](std::uint8_t key) { return focused && keys.contains(key); };
        menu.take(input);
    }
    void wait(double seconds)
    {
        for (const double until = now + seconds; now < until;) take();
    }
    void hold(std::uint32_t buttons) { pad.now.buttons |= buttons, take(); }
    void let_go(std::uint32_t buttons) { pad.now.buttons &= ~buttons, take(); }
    void press(std::uint32_t buttons) { hold(buttons), let_go(buttons); }
    void hold_key(std::string_view name) { keys.insert(*platform::key_of(name)), take({.key = name}); }
    void let_go_key(std::string_view name) { keys.erase(*platform::key_of(name)), take(); }
    void key(std::string_view name) { hold_key(name), let_go_key(name); }

    std::string chosen()
    {
        for (const auto &text : menu.draw().text)
            if (text.rgba == chosen_ink && text.align == renderer::Overlay::Align::left) return name_of(text.words);
        return {};
    }
    void go_to(std::string_view label)
    {
        for (int i = 0; i < 40 && chosen() != label; ++i) key("Down");
        if (chosen() != label) std::printf("there is no line %s\n", std::string(label).c_str());
        CHECK(chosen() == label);
    }
    void enter(std::string_view label) { go_to(label), key("Enter"); }
    std::string value(std::string_view label)
    {
        go_to(label);
        bool found = false;
        for (const auto &text : menu.draw().text) {
            if (found && text.words != "‹" && text.words != "›") return text.words;
            found |= text.rgba == chosen_ink && name_of(text.words) == label;
        }
        return {};
    }
    std::string sentence()
    {
        for (const auto &text : menu.draw().text)
            if (text.wrap) return text.words;
        return {};
    }
    std::string below_sentence()
    {
        const auto image = menu.draw();
        const auto first = std::ranges::find(image.text, true, &renderer::Overlay::Text::wrap);
        if (first == image.text.end()) return {};
        for (const auto &text : image.text)
            if (text.wrap && text.y >= first->y + first->room) return text.words;
        return {};
    }
    bool says(std::string_view words)
    {
        const auto all = sentence();
        if (all.find(words) != all.npos) return true;
        std::printf("it says: %s\n", all.c_str());
        return false;
    }
    // Over the running game. Empty: nothing
    std::string notice()
    {
        const auto text = menu.opened() ? decltype(menu.draw().text){} : menu.draw().text;
        return text.empty() ? "" : text[0].words;
    }
    using Place = std::pair<int, int>;
    Place place(std::string_view words)
    {
        for (const auto &line : menu.draw().text)
            if (line.words == words || name_of(line.words) == words) return {int(line.x + line.width / 2), int(line.y + line.room / 2)};
        std::printf("nothing says %s\n", std::string(words).c_str());
        CHECK(false);
        return {};
    }
    void click(Place at) { take({.click = true, .moved = true, .x = at.first, .y = at.second}); }
    void click(std::string_view words) { wait(.6), click(place(words)); } // nobody has read a page sooner that has just come
    void move(Place to) { take({.moved = true, .x = to.first, .y = to.second}); }
    void move(std::string_view words) { move(place(words)); }
    void open(const Way &way)
    {
        if (menu.opened()) key("F1");
        key("F1");
        CHECK(menu.opened());
        for (const auto line : way) enter(line);
    }
};

// Opening and closing. What was pressed in the menu must not reach the game, and what the player holds for the game must not be in the way.
void presses()
{
    Player p("xbox");
    p.hold(l3 | r3);
    p.wait(0.95);
    CHECK(!p.menu.opened());
    p.wait(0.1);
    CHECK(p.menu.opened());
    p.wait(3);
    CHECK(p.menu.opened()); // once for each press
    p.press(circle);
    CHECK(!p.menu.opened() && p.menu.holds());
    p.let_go(l3);
    CHECK(p.menu.holds());
    p.let_go(r3);
    CHECK(!p.menu.holds());

    p.pad.model = "dualsense";
    p.hold(l3 | r3), p.wait(2);
    CHECK(!p.menu.opened()); // it has the touchpad for that
    p.let_go(l3 | r3), p.hold(touchpad);
    CHECK(p.menu.opened());
    p.let_go(touchpad), p.hold(touchpad);
    CHECK(!p.menu.opened() && p.menu.holds());
    p.let_go(touchpad);
    CHECK(!p.menu.holds());
    p.menu.values.menu_button = "sticks";
    p.press(touchpad);
    CHECK(!p.menu.opened());
    p.hold(l3 | r3), p.wait(1.1), p.let_go(l3 | r3);
    CHECK(p.menu.opened());

    p.hold(cross); // Go on
    CHECK(!p.menu.opened() && p.menu.holds());
    p.let_go(cross);
    CHECK(!p.menu.holds());

    p.hold(square | down), p.hold_key("W"); // held since before, for the game
    p.hold_key("F1");
    CHECK(p.menu.opened());
    p.wait(2);
    CHECK(p.chosen() == "Go on"); // no line was chosen with this
    for (int i = 0; i < 9; ++i) p.take({.key = "F1", .repeated = true});
    CHECK(p.menu.opened());
    p.let_go_key("F1"), p.hold_key("Escape");
    CHECK(!p.menu.opened() && p.menu.holds());
    p.let_go_key("Escape");
    CHECK(!p.menu.holds() && p.keys.contains('W') && p.pad.now.buttons == (square | down));
    p.let_go(square | down), p.let_go_key("W");

    p.key("F1"), p.hold_key("Enter");
    CHECK(p.menu.holds());
    p.focused = false, p.take(); // with Alt+Tab, for example: here nobody hears that the key goes up
    CHECK(!p.menu.holds());
    p.focused = true, p.let_go_key("Enter");

    Menu script; // without a keyboard: a key that is pressed is not held
    script.take({.key = "F1"});
    CHECK(script.opened());
    script.take({.key = "F1"});
    CHECK(!script.opened() && !script.holds());

    // Somebody has chosen a button of the menu for opening it. Inside it still does what it says there.
    p.menu.values.menu_button = "cross";
    p.press(cross);
    CHECK(!p.menu.opened()); // the game has it
    p.menu.values.controller[Action::cross] = touchpad;
    p.press(cross), p.press(down), p.press(cross);
    CHECK(p.menu.opened() && p.chosen() == "Window size");
    p.press(circle), p.press(circle);
    CHECK(!p.menu.opened());

    // One press never does two things. Here the game has the touchpad, so this controller is like one without it.
    p.menu.values.menu_button = "automatic";
    p.press(touchpad);
    CHECK(!p.menu.opened());
    p.hold(l3 | r3), p.wait(0.9);
    CHECK(!p.menu.opened());
    p.wait(0.2), p.let_go(l3 | r3);
    CHECK(p.menu.opened());
    p.press(circle);
    p.menu.values.controller = {};
    p.press(touchpad);
    CHECK(p.menu.opened());
}

// Nobody can know of a menu that no picture of the game names. It is told once (screen_tests), and to everybody who presses Escape in the game.
void way_in()
{
    for (const char *button : {"automatic", "touchpad", "mute", "gl", "c", "none"}) {
        Player xbox("xbox");
        xbox.menu.values.menu_button = button;
        xbox.hold(l3 | r3), xbox.wait(1.1);
        const bool none = xbox.menu.values.menu_button == "none";
        CHECK(xbox.menu.opened() == !none);
        CHECK(xbox.menu.way_in() == (none ? "F1 opens the menu." : "F1 opens the menu. On a controller, press both sticks for a second."));
    }
    Player p;
    auto &values = p.menu.values;
    CHECK(p.notice().empty());
    p.key("Escape");
    CHECK(p.notice() == "F1 opens the menu. On a controller, click the touchpad.");
    p.wait(9.5);
    CHECK(!p.notice().empty());
    p.wait(1);
    CHECK(p.notice().empty());
    p.key("F1"), p.key("Escape"); // that one closes the menu
    CHECK(!p.menu.opened() && p.notice().empty());

    struct Case {
        const char *key, *button, *says;
    };
    for (const auto &[key, button, says] : {Case{"F1", "sticks", "F1 opens the menu. On a controller, press both sticks for a second."}, {"LeftShift", "mute", "Left Shift opens the menu. On a controller, press Mute."},
                                            {"F1", "none", "F1 opens the menu."}, {"F1", "cross", "F1 opens the menu. On a controller, press both sticks for a second."}, {"", "none", ""},
                                            {"", "automatic", "The menu opens with a controller: click the touchpad."}}) {
        values.menu_key = key, values.menu_button = button;
        p.key("Escape");
        CHECK(p.notice() == says);
    }
    values.menu_key = "F1", values.menu_button = "automatic";
    values.controller[Action::select] = touchpad;
    CHECK(p.menu.way_in() == "F1 opens the menu. On a controller, press both sticks for a second.");
    p.wait(11);
    values.keys[Action::start] = {*platform::key_of("Escape")}; // now the game has it
    p.key("Escape");
    CHECK(!p.menu.opened() && p.notice().empty());
    values.keys = {}, values.speed_key = "Escape";
    p.key("Escape");
    CHECK(p.notice().empty());
}

void close_by_controller()
{
    Player p;
    p.press(touchpad);
    CHECK(std::ranges::any_of(p.menu.draw().text, [](const auto &line) { return line.words == "Close the game"; }));
    p.press(up), p.press(up);
    CHECK(p.chosen() == "Close the game");
    p.hold(cross), p.wait(1);
    CHECK(p.chosen() == "Go back" && p.sentence() == "What the game has not saved is lost.");
    p.let_go(cross), p.press(circle);
    CHECK(p.chosen() == "Close the game" && !p.menu.closing());
    p.press(cross), p.press(cross);
    CHECK(p.chosen() == "Close the game" && !p.menu.closing());
    p.press(cross), p.press(down), p.hold(cross);
    CHECK(p.menu.closing() && !p.menu.opened() && !p.menu.holds() && !p.menu.start_again());

    Player replay("xbox");
    replay.menu.replaying = true;
    replay.key("Escape");
    CHECK(replay.notice().empty()); // only the question about closing is available here
    replay.hold(l3 | r3), replay.wait(1.1), replay.let_go(l3 | r3);
    CHECK(replay.chosen() == "Go back");
    replay.press(circle);
    CHECK(!replay.menu.opened() && !replay.menu.closing());
    replay.key("F1"), replay.press(down), replay.press(cross);
    CHECK(replay.menu.closing() && !replay.menu.changed());
}

// The port uses the physical buttons, even if the player has swapped them for the game.
void controller_hints()
{
    struct Hints { const char *model, *select, *back; };
    for (const auto &[model, select, back] : {Hints{"switch2", "B   Select", "A   Back"}, Hints{"xbox", "A   Select", "B   Back"},
                                             Hints{"dualsense", "Cross   Select", "Circle   Back"}, Hints{"dualshock4", "Cross   Select", "Circle   Back"},
                                             Hints{"other", "Bottom face   Select", "Right face   Back"}}) {
        Player p(model);
        auto &layout = p.menu.values.controller;
        std::swap(layout[Action::cross], layout[Action::circle]);
        p.key("F1"), p.press(up), p.press(up), p.press(cross);
        CHECK(p.chosen() == "Go back");
        const auto image = p.menu.draw();
        CHECK(std::ranges::count(image.text, select, &renderer::Overlay::Text::words) == 1);
        CHECK(std::ranges::count(image.text, back, &renderer::Overlay::Text::words) == 1);
        p.press(down), p.press(circle);
        CHECK(!p.menu.closing() && p.chosen() == "Close the game");
        p.connected = false, p.take();
        CHECK(std::ranges::count(p.menu.draw().text, "Enter   Select", &renderer::Overlay::Text::words) == 1);
    }
}

// A direction used to reach a question must not select the answer which drops unsaved progress.
void fresh_answer()
{
    Player p;
    p.open({}), p.go_to("Mods"), p.hold(down);
    CHECK(p.chosen() == "Close the game");
    p.press(cross), p.wait(1);
    CHECK(p.chosen() == "Go back");
    p.let_go(down), p.press(cross);
    CHECK(!p.menu.closing() && p.chosen() == "Close the game");

    p.key("Up"), p.hold_key("Down"), p.press(cross);
    p.take({.key = "Down", .repeated = true});
    CHECK(p.chosen() == "Go back");
    p.let_go_key("Down"), p.key("Down");
    CHECK(p.chosen() == "Close the game");
    p.key("Enter");
    CHECK(p.menu.closing());
}

// The light marks are the physical sticks. The green ones show the layout the game will receive.
void stick_preview()
{
    Player p;
    p.open({"Controls"}), p.go_to("Swap sticks");
    const auto dots = [&](unsigned ink) {
        std::vector<unsigned> places;
        for (const auto &plate : p.menu.draw().plates)
            if (plate.rgba == ink && plate.area.width == plate.area.height) places.push_back(plate.area.x);
        CHECK(places.size() == 2);
        return places;
    };
    constexpr unsigned green = 0x75ebd5ff, white = 0xfff8eaff;
    const auto rest = dots(green);
    p.pad.now.left = {255, 128}, p.take();
    const auto physical = dots(white);
    CHECK(dots(green)[0] > rest[0] && dots(green)[1] == rest[1]);
    p.press(cross);
    CHECK(p.menu.values.swap_sticks && dots(white) == physical);
    CHECK(dots(green)[0] == rest[0] && dots(green)[1] > rest[1]);

    p.menu.values.dpad_stick = "right";
    CHECK(dots(green) == rest && dots(white) == physical);
    p.menu.values.model_buttons["dualsense"][Action::left] = square;
    p.hold(square);
    CHECK(dots(green)[0] == rest[0] && dots(green)[1] < rest[1]);
    p.let_go(square);
    CHECK(dots(green) == rest);
}

// Direct response starts on the first step past rest. Two different reports can round to the same raw byte.
void direct_preview()
{
    for (const std::string model : {"dualsense", "dualshock4", "xbox"}) {
        Player p(model);
        p.open({"Controls"});
        p.menu.values.stick = "direct";
        platform::Pads pads(made_up(p.menu.values));
        auto pad = std::make_shared<Fake>("Test", model, "usb", "1");
        pads.add(pad);
        p.menu.values.player1 = pad->id;
        const auto dot = [&](bool moved) {
            if (model == "xbox") {
                pad->publish(platform::from_xinput(0, 0, 0, moved ? 2750 : 2720, 0, 0, 0));
            } else {
                using namespace platform::sony;
                const bool sense = model == "dualsense";
                std::array<std::uint8_t, 64> report{1, 128, 128, 128, 128};
                report[sense ? 8 : 5] = 8;
                if (moved) report[1] = 137;
                pad->publish(read_report(sense ? Model::dualsense : Model::dualshock4, Link::usb, report).value());
            }
            CHECK(pads.read(0).sticks[2] == (moved ? 174 : 128));
            p.pad = pads.devices().front();
            p.take();
            for (const auto &plate : p.menu.draw().plates)
                if (plate.rgba == 0x75ebd5ff && plate.area.width == plate.area.height) return plate.area.x;
            CHECK(false);
            return 0u;
        };
        CHECK(platform::dead_zone(p.menu.values, model) == (model == "xbox" ? 10u : 8u));
        const auto centre = dot(false), moved = dot(true);
        CHECK(moved >= centre + 8 && moved <= centre + 10);
    }
}

void navigation()
{
    Player p;
    p.key("F1");
    p.hold(down);
    CHECK(p.chosen() == "Picture");
    p.wait(0.3);
    CHECK(p.chosen() == "Picture");
    p.wait(0.15);
    CHECK(p.chosen() == "Sound");
    p.wait(3);
    CHECK(p.chosen() == "About"); // a long press stops at the end
    p.let_go(down), p.press(down);
    CHECK(p.chosen() == "Go on"); // a new one goes round
    p.key("Up");
    CHECK(p.chosen() == "About");
    p.take({.key = "Down", .repeated = true});
    CHECK(p.chosen() == "About");
    p.key("Home");
    CHECK(p.chosen() == "Go on");
    p.key("End");
    CHECK(p.chosen() == "About");
    p.key("F1");

    p.pad.now.left = {128, 255}; // somebody walks and opens the menu
    p.take(), p.key("F1"), p.wait(1);
    CHECK(p.chosen() == "Go on");
    p.pad.now.left = {128, 190}, p.wait(1);
    CHECK(p.chosen() == "Go on");
    p.pad.now.left = {}, p.take();
    p.pad.now.left = {120, 250}, p.take();
    CHECK(p.chosen() == "Picture");
    p.pad.now.left = {}, p.take();
    p.enter("Controls"), p.go_to("Swap sticks");
    p.pad.now.left = {255, 128}, p.wait(1); // there the player only tries the stick
    CHECK(!p.menu.values.swap_sticks);
    p.pad.now.left = {}, p.press(right);
    CHECK(p.menu.values.swap_sticks);
    p.key("Escape");
    CHECK(p.chosen() == "Controls"); // back where the player came from
    p.enter("Controls"), p.enter("Keyboard"), p.key("Backspace");
    CHECK(p.chosen() == "Keyboard");

    // The two circles show the controller that was used last.
    Menu two;
    const auto devices = [](std::uint8_t first, std::uint8_t second) {
        platform::Device a{"a", "One", "xbox", "usb", 1, "", {}}, b{"b", "Two", "switch2", "usb", 0, "", {}};
        a.now.left.x = first, b.now.left.x = second;
        return std::vector{a, b};
    };
    two.take({.key = "F1"});
    for (int i = 0; i < 3; ++i) two.take({.key = "Down"});
    two.take({.key = "Enter"});
    const auto circles = [&](std::uint8_t first, std::uint8_t second) {
        two.take({.devices = devices(first, second)});
        std::vector<unsigned> places;
        for (const auto &plate : two.draw().plates) places.push_back(plate.area.x);
        return places;
    };
    const auto rest = circles(128, 128), right = circles(255, 128);
    CHECK(right != rest);
    CHECK(std::ranges::count(two.draw().text, "A   Select", &renderer::Overlay::Text::words) == 1);
    CHECK(circles(255, 255) == right); // as long as one is tilted, the other may only be its copy
    CHECK(circles(128, 255) == rest);
    CHECK(circles(128, 128) == rest);
    CHECK(circles(128, 255) == right);
    CHECK(std::ranges::count(two.draw().text, "B   Select", &renderer::Overlay::Text::words) == 1);
}

struct ReportingPad : platform::Controller {
    explicit ReportingPad(const char *kind, bool steam = false) : Controller("Test", kind, "usb", "1") { set_made_up(steam, steam); }
    void hold(unsigned buttons, double when) { publish(platform::Reading(platform::Physical{buttons, {}, {}}), when); }
};

// Steam and others show a controller a second time, as one for the Xbox. The hints keep the names of the real one.
void second_time()
{
    Menu menu;
    platform::Device real{"a", "One", "dualsense", "usb", 1, "", {}}, copy{"b", "Two", "xbox", "other", 0, "", {}};
    const auto names = [&](const platform::Physical &first, const platform::Physical &second) {
        real.now = first, copy.now = second;
        menu.take({.devices = {real, copy}});
        const auto text = menu.draw().text;
        return std::ranges::any_of(text, [](const auto &line) { return line.words == "Circle   Go on"; });
    };
    menu.take({.key = "F1"});
    const platform::Physical rest, presses{r1, {}, {}}, tilts{0, {}, {128, 255}}, both{l1, {0, 128}, {}};
    for (const auto &now : {presses, tilts, both}) {
        CHECK(names(now, rest) && names(now, now) && names(rest, now) && names(rest, rest)); // a little late
        CHECK(names(now, now) && names(rest, rest)); // in the same moment
    }
    CHECK(!names(rest, presses)); // that one alone: now it is really used
    CHECK(!names(rest, rest) && names(tilts, rest));

    // One Cross opens the confirmation. Its delayed twin must not select Go back.
    for (bool native_first : {true, false}) {
        Player p;
        p.open({}), p.go_to("Close the game");
        copy.steam = true;
        const auto poll = [&](bool sony, bool steam) {
            p.pad.now.buttons = sony ? cross : 0;
            copy.now = {};
            copy.now.buttons = steam ? cross : 0;
            p.now += .005;
            p.menu.take({.devices = {p.pad, copy}, .now = p.now});
        };
        poll(false, false);
        poll(native_first, !native_first), poll(native_first, !native_first);
        CHECK(p.chosen() == "Go back");
        poll(true, true), poll(true, true);
        CHECK(p.chosen() == "Go back");
        poll(false, true), poll(true, true), poll(true, true); // genuine re-tap while Steam lingers
        CHECK(p.chosen() == "Close the game");
    }

    // Press, neutral, mirror, neutral, each 15 ms apart. Neither confirmation
    // may be answered by its own copy, but another tap on that slot must work.
    for (bool native_first : {true, false}) for (const auto button : {cross, left}) {
        Player p;
        p.open({"Controls", button == cross ? "Keyboard" : "Controller buttons"});
        p.go_to(button == cross ? "Usual keys" : "L2");
        p.menu.values.keys[Action::cross] = {'M'};
        const auto original = p.menu.values.text();
        platform::Pads pads({.focused = [] { return true; }, .key_down = {}, .search = false});
        auto sony = std::make_shared<ReportingPad>("dualsense"), steam = std::make_shared<ReportingPad>("xbox", true);
        pads.add(sony), pads.add(steam);
        const auto poll = [&](bool native, bool translated) {
            p.now += .015;
            sony->hold(native ? button : 0, p.now), steam->hold(translated ? button : 0, p.now);
            p.menu.take({.devices = pads.devices(), .now = p.now});
        };
        poll(false, false);
        poll(native_first, !native_first), poll(false, false);
        CHECK(p.says(button == cross ? "Press again to put every key back." : "Press Left again to clear L2."));
        poll(!native_first, native_first), poll(false, false);
        CHECK(!p.menu.changed() && p.menu.values.text() == original);
        poll(!native_first, native_first), poll(false, false);
        CHECK(p.menu.changed());
        if (button == cross) CHECK(p.menu.values.keys == platform::KeyMap{});
        else CHECK(p.menu.values.controller[Action::l2] == 0);
    }

    // The UI can sample Left held twice with a real release in between.
    Player p;
    p.open({"Controls", "Controller buttons"}), p.go_to("L2");
    p.pad.faces.left = {p.now + .005, 1};
    p.hold(left);
    CHECK(p.says("Press Left again to clear L2."));
    p.pad.faces.left = {p.now + .005, 2};
    p.take();
    CHECK(p.menu.values.controller[Action::l2] == 0);
}

// The menu can miss several reports while painting a new row.
void canceled_back()
{
    platform::Pads pads({.focused = [] { return true; }, .key_down = {}, .search = false});
    auto pro = std::make_shared<ReportingPad>("switch2"), steam = std::make_shared<ReportingPad>("xbox", true);
    pads.add(pro), pads.add(steam);
    Player p;
    p.open({"Close the game"});
    const double start = p.now + .1;
    const auto poll = [&](double after) { p.menu.take({.devices = pads.devices(), .now = start + after}); };
    pro->hold(0, start - .01), steam->hold(0, start - .01);
    poll(-.01);
    CHECK(p.chosen() == "Go back");
    pro->hold(down | circle, start);
    poll(0); // Down moves onto Close and cancels Back.
    pro->hold(down, start + .030);
    poll(.035);
    steam->hold(down | cross, start + .040);
    steam->hold(down | cross | r1, start + .055);
    poll(.056), poll(.115);
    CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");

    // With A still held after changing rows, the opposite copy can arrive
    // outside the pairing window. It must not choose Close on expiry.
    pro->hold(0, start + .130), steam->hold(0, start + .130);
    poll(.130);
    p.menu.take({.devices = pads.devices(), .key = "Up", .now = start + .140});
    CHECK(p.chosen() == "Go back");
    pro->hold(down | circle, start + .150);
    poll(.150), poll(.200);
    steam->hold(down | cross, start + .205);
    poll(.205), poll(.270);
    CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
    pro->hold(0, start + .280), steam->hold(0, start + .280);
    poll(.280);
    pro->hold(cross, start + .290);
    poll(.290), poll(.300);
    CHECK(p.menu.closing());
}

// A translated tap must never both open and leave a page or choose Close before Back.
void translated_buttons()
{
    // F1 must ignore a button held during gameplay on every visit.
    {
        Player game;
        game.open({}), game.key("Escape");
        CHECK(!game.menu.opened());
        game.hold(cross), game.open({}), game.take();
        CHECK(game.menu.opened() && game.chosen() == "Go on");
        game.let_go(cross), game.press(cross);
        CHECK(!game.menu.opened());
    }
    // A brief A before opening or returning to F1 must not select Go on via Steam.
    for (bool returning : {false, true}) {
        Player game("switch2");
        platform::Device steam{"copy", "Steam", "xbox", "other", 0, "", {}, true};
        if (returning) {
            game.open({});
            game.take({.devices = {steam}, .focused = false});
        }
        game.pad.faces.circle = {game.now + .002, 1};
        game.take({.devices = {steam}, .key = returning ? "" : "F1"});
        game.take({.devices = {steam}});
        steam.now.buttons = cross;
        steam.faces.cross = {game.now + .010, 1};
        game.take({.devices = {steam}});
        steam.now.buttons = 0;
        for (int i = 0; i < 8; ++i) game.take({.devices = {steam}});
        CHECK(game.menu.opened() && game.chosen() == "Go on");
    }
    // With background input disabled, a whole Sony tap can precede the first neutral sample.
    const auto on_return = [](bool steam, unsigned button, double age, bool copied) {
        Player game;
        game.open({"Close the game"}), game.key("Down");
        CHECK(game.chosen() == "Close the game");
        platform::Pads pads({.focused = [] { return true; }, .key_down = {}, .search = false});
        auto sony = std::make_shared<ReportingPad>("dualsense"), xbox = std::make_shared<ReportingPad>("xbox", steam);
        pads.add(sony), pads.add(xbox);
        const auto back = game.now + .1;
        const auto poll = [&](double at) { game.menu.take({.devices = pads.devices(), .now = back + at}); };
        sony->hold(0, back - .090), xbox->hold(0, back - .090);
        poll(-.090);
        game.menu.take({.now = back - .080, .focused = false});
        sony->hold(button, back - age), sony->hold(0, back - .005);
        poll(0);
        xbox->hold(cross, back + .015), poll(.015);
        xbox->hold(0, back + .030), poll(.030);
        if (copied) {
            CHECK(!game.menu.closing() && game.chosen() == "Close the game");
            // Only one copy. A second tap belongs to the player.
            xbox->hold(cross, back + .035), poll(.035);
            xbox->hold(0, back + .045), poll(.045);
        }
        CHECK(game.menu.closing());
    };
    on_return(true, cross, .025, true);
    on_return(true, cross, .010, true); // both Xbox taps inside 50 ms
    on_return(true, cross, .040, false); // 55 ms between downs
    on_return(true, circle, .025, false);
    on_return(false, cross, .025, false); // independent Xbox
    // A held button can be released before F1 polls again. Its late copy is still old.
    {
        Player game("switch2");
        platform::Device steam{"copy", "Steam", "xbox", "other", 0, "", {}, true};
        game.take({.devices = {steam}});
        game.pad.now.buttons = circle;
        game.pad.faces.circle.when = game.now + .01;
        game.take({.devices = {steam}, .key = "F1"});
        game.pad.now.buttons = 0;
        game.take({.devices = {steam}});
        steam.now.buttons = cross;
        steam.faces.cross.when = game.now + .01;
        game.take({.devices = {steam}});
        steam.now.buttons = 0;
        for (int i = 0; i < 8; ++i) game.take({.devices = {steam}});
        CHECK(game.menu.opened() && game.chosen() == "Go on");
    }
    for (const int offset : {-1, 0, 1}) {
        Player p("switch2");
        platform::Device steam{"xbox:1", "Steam", "xbox", "other", 0, "", {}, true};
        const auto sample = [&](unsigned pro, unsigned copy) {
            p.pad.now.buttons = pro;
            steam.now.buttons = copy;
            p.take({.devices = {steam}});
        };
        const auto press = [&](unsigned pro, unsigned copy) {
            for (int i = -1; i <= 3; ++i) sample(i == 0 ? pro : 0, i == offset ? copy : 0);
            CHECK(p.menu.opened() && !p.menu.closing());
        };
        p.open({}), p.go_to("Close the game"), sample(0, 0);
        press(cross, circle); // B
        CHECK(p.chosen() == "Go back");
        CHECK(std::ranges::count(p.menu.draw().text, "B   Select", &renderer::Overlay::Text::words) == 1);
        sample(down, 0), sample(0, 0);
        press(circle, cross); // A must not choose Close
        CHECK(p.chosen() == "Close the game");
        p.key("Enter"), p.key("Down"), sample(0, 0);
        sample(0, cross), sample(0, cross), sample(circle, cross), sample(0, 0);
        CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
        steam.faces = {{1}, {1}};
        p.pad.faces = {{2}, {2}};
        press(cross, circle); // too far apart to assume they were one press
        CHECK(p.chosen() == "Close the game");
        sample(square, 0), sample(0, 0);
        sample(0, cross); // while waiting, keep the last known controller's names
        CHECK(std::ranges::count(p.menu.draw().text, "B   Select", &renderer::Overlay::Text::words) == 1);
        for (int i = 0; i < 6; ++i) sample(0, 0); // no matching Pro report
        CHECK(p.chosen() == "Go back");
        sample(0, circle);
        for (int i = 0; i < 6; ++i) sample(0, 0);
        CHECK(p.chosen() == "Close the game");

        // Neither a changed selection nor focus loss can inherit the pending Select.
        p.key("Enter"), sample(0, 0), sample(0, cross), sample(down, 0);
        for (int i = 0; i < 6; ++i) sample(0, 0);
        CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
        sample(0, cross);
        steam.silent = p.pad.silent = true;
        sample(0, 0);
        steam.silent = p.pad.silent = false;
        for (int i = 0; i < 6; ++i) sample(0, 0);
        CHECK(p.menu.opened() && !p.menu.closing());
        sample(0, cross);
        steam.now.buttons = 0;
        p.take({.devices = {steam}, .focused = false}); // background input remains enabled
        for (int i = 0; i < 6; ++i) sample(0, 0);
        CHECK(p.menu.opened() && !p.menu.closing());
        p.key("Escape"), sample(0, 0);

        // An independent Xbox has the same connection name. Opposed presses wait for full release.
        steam.steam = false;
        sample(0, 0);
        press(cross, circle);
        CHECK(p.chosen() == "Close the game");
        sample(0, cross), sample(0, 0);
        CHECK(p.chosen() == "Go back");
        // A decision in flight for Go back must not activate Close on the next poll.
        sample(cross, 0), sample(down, 0), sample(0, 0);
        CHECK(p.menu.opened() && !p.menu.closing());
        sample(0, circle), sample(0, 0);
        CHECK(p.chosen() == "Close the game");
        sample(cross, cross), sample(0, 0); // both reports agree on the position
        CHECK(p.chosen() == "Go back");
    }
    Player p("switch2");
    platform::Device steam{"xbox:1", "Steam", "xbox", "other", 0, "", {}, true};
    const auto sample = [&](unsigned pro, unsigned copy) {
        p.pad.now.buttons = pro;
        steam.now.buttons = copy;
        p.take({.devices = {steam}});
    };
    p.open({}), p.go_to("Close the game"), sample(0, 0);
    sample(cross, 0), sample(0, 0);
    CHECK(p.chosen() == "Go back");
    sample(0, circle);
    for (int i = 0; i < 8; ++i) sample(0, 0);
    CHECK(p.chosen() == "Go back");
    // Down changes the row and cancels A. Its late Steam copy must never choose Close.
    p.pad.faces.circle.when = p.now + .01;
    for (int i = 0; i < 12; ++i) {
        if (i == 4) steam.faces.cross.when = p.now + .01;
        sample(down | (i < 3 ? circle : 0), i < 4 ? 0 : down | (i < 7 ? cross : 0));
    }
    sample(0, 0);
    CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
    p.pad.faces = steam.faces = {};
    p.key("Escape");
    // The previous copy is still held when the next A tap changes the row.
    for (int ms = 0; ms <= 240; ms += 10) {
        if (ms == 0) p.pad.faces.cross.when = p.now + .01;
        if (ms == 40) steam.faces.circle.when = p.now + .01;
        if (ms == 120) p.pad.faces.circle.when = p.now + .01;
        if (ms == 160) steam.faces.cross.when = p.now + .01;
        if (ms == 160) p.now += .015; // Steam reported at 160 ms, the menu polls at 175 ms
        const auto state = [](int t) {
            if (t < 0) return 0u;
            if (t < 100) return static_cast<unsigned>(cross);
            if (t < 120) return 0u;
            return down | (t < 150 ? circle : 0u);
        };
        const auto copy = state(ms - 40);
        sample(state(ms), (copy & down) | (copy & cross ? circle : 0u) | (copy & circle ? cross : 0u));
        if (ms == 10) CHECK(p.chosen() == "Go back");
    }
    sample(0, 0);
    CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
    p.pad.faces = steam.faces = {};
    p.key("Escape");
    // The Steam half arrives before a page change, a row change, then a focus change.
    sample(0, 0), sample(0, circle), p.take({.devices = {steam}, .key = "Enter"});
    sample(0, 0), sample(cross, 0), sample(0, 0);
    CHECK(p.chosen() == "Go back");
    sample(0, circle), sample(down, 0), sample(cross, 0), sample(0, 0);
    CHECK(p.menu.opened() && !p.menu.closing() && p.chosen() == "Close the game");
    sample(0, circle), p.take({.devices = {steam}, .focused = false});
    sample(0, 0), sample(cross, 0), sample(0, 0);
    CHECK(p.menu.opened() && !p.menu.closing());
    p.key("Escape");
    p.enter("Controls"), p.enter("Controller buttons"), p.go_to("Triangle"), sample(0, 0);
    sample(cross, 0), sample(0, 0), sample(0, circle), sample(0, 0);
    CHECK(p.says("Press the button for: Triangle"));
    sample(circle, 0), sample(0, 0);
    CHECK(p.menu.values.controller[Action::triangle] == circle);
    for (int i = 0; i < 6; ++i) sample(0, 0); // the next Steam tap is independent of this assignment
    sample(0, circle), p.take({.devices = {steam}, .key = "Enter"});
    sample(0, 0), sample(cross, 0), sample(0, 0);
    CHECK(p.says("Press the button for: Triangle"));
    sample(triangle, 0), sample(0, 0);
    CHECK(p.menu.values.controller[Action::triangle] == triangle);
    // A new translated tap binds the physical position exactly once.
    p.key("Enter"), sample(0, 0), sample(0, circle), sample(0, 0), sample(0, 0);
    sample(cross, 0), sample(0, 0);
    CHECK(p.menu.values.controller[Action::triangle] == cross && !p.sentence().starts_with("Press the button for:"));
    p.open({}), p.go_to("Close the game");
    p.connected = false, p.take();
    p.connected = true, p.hold(cross), p.take();
    CHECK(p.chosen() == "Close the game");
    p.let_go(cross), p.hold(cross | circle), p.let_go(circle), p.take();
    CHECK(p.chosen() == "Close the game" && !p.menu.closing());
    p.let_go(cross), p.press(cross);
    CHECK(p.chosen() == "Go back");
}

void mouse()
{
    Player p;
    p.open({});
    p.move("Speed"); // Windows says where it lies, as soon as the pointer is there
    CHECK(p.chosen() == "Go on");
    p.move("Sound");
    CHECK(p.chosen() == "Sound");
    p.key("Down"), p.move("Controls"), p.key("Down");
    p.move("Controls"); // it has not moved
    CHECK(p.chosen() == "Speed");
    p.click("Sound");
    p.click("Volume");
    CHECK(p.menu.values.volume == 80); // whoever only wants to choose the line
    p.click("‹");
    CHECK(p.menu.values.volume == 75);
    for (int i = 0; i < 2; ++i) p.click(p.place("›")); // the arrows also take quick clicks
    CHECK(p.menu.values.volume == 85);
    p.click("Mute");
    CHECK(p.menu.values.mute);
    p.click("Esc   Back");
    CHECK(p.chosen() == "Sound");
    p.take({.wheel = -60});
    CHECK(p.chosen() == "Sound"); // half a notch, as from a touchpad
    p.take({.wheel = -60});
    CHECK(p.chosen() == "Controls");
    p.take({.wheel = -1200});
    CHECK(p.chosen() == "About");
    p.take({.wheel = 360});
    CHECK(p.chosen() == "Speed");
    p.take({.back = true});
    CHECK(!p.menu.opened());

    // The list never moves away under the pointer.
    p.open({"Controls", "Keyboard"});
    for (int i = 0; i < 12; ++i) p.key("Down");
    const auto lines = [&] {
        std::vector<std::string> all;
        for (const auto &text : p.menu.draw().text)
            if (text.align == renderer::Overlay::Align::left && !text.wrap) all.push_back(name_of(text.words));
        all.pop_back(); // the hint, which is not the same for all of them
        return all;
    };
    const auto before = lines();
    p.take({.moved = true, .x = 1, .y = 1});
    for (std::size_t i = 1; i < before.size(); ++i) { // without the title
        p.move(before[i]);
        CHECK(p.chosen() == before[i] && lines() == before);
    }
    p.take({.wheel = 12000});
    CHECK(p.chosen() == "Left stick up");
    p.click("In the game"); // a heading is no line
    CHECK(p.chosen() == "Left stick up" && p.says("Walks this way."));
}

const std::vector<Way> pages{{}, {"Picture"}, {"Sound"}, {"Controls"}, {"Controls", "Controller buttons"}, {"Controls", "Keyboard"}, {"Speed"}, {"Mods"}, {"About"}};

// Everybody is used to them from Windows. The second half must not do anything on the page that has just come, and a click too many changes nothing.
void double_clicks()
{
    // With other sizes the second click finds other lines on the page that has just come.
    for (const unsigned size : {100u, 115u, 130u, 150u, 170u}) {
        Player p;
        p.menu.cards = {"Card one"}, p.menu.values.text_size = size;
        const auto usual = p.menu.values.text();
        for (const auto &page : pages) {
            p.open(page);
            std::set<std::string> lines;
            for (auto line = p.chosen(); lines.insert(line).second; p.key("Down"), line = p.chosen())
                for (const double between : {0.02, 0.4}) {
                    const auto at = p.place(line);
                    p.wait(1), p.click(at);
                    const auto sentence = p.sentence();
                    p.wait(between), p.click(at);
                    // Nor does another line wait for a press now, which the next key would then be.
                    const bool same = sentence.starts_with("Press the ") || !p.sentence().starts_with("Press the ");
                    if (p.menu.values.text() != usual || p.menu.pace() != 100 || !same) std::printf("a double click on %s does something\n", line.c_str());
                    CHECK(p.menu.values.text() == usual && p.menu.pace() == 100 && same);
                    p.key("Escape"), p.open(page), p.go_to(line); // it may wait for a press, or be another page
                }
        }
    }
    Player p;
    p.open({"Controls", "Keyboard"}), p.go_to("Usual keys"); // a question, and no answer in the same moment
    p.menu.values.menu_key = "F2";
    p.click("Usual keys"), p.wait(0.1), p.click(p.place("Usual keys"));
    CHECK(p.menu.values.menu_key == "F2" && p.says("Press again"));
    p.click("Usual keys");
    CHECK(p.menu.values.menu_key == "F1" && p.says("The usual keys are back"));
}

void buttons()
{
    Player p("xbox");
    p.open({"Controls", "Controller buttons"});
    const auto &common = p.menu.values.controller;
    CHECK(p.value("Cross") == "A" && p.value("L2") == "LT" && p.value("Start") == "Menu");
    p.pad.model = "switch2", p.take();
    CHECK(p.value("Cross") == "B" && p.value("Circle") == "A" && p.value("Select") == "Minus");
    CHECK(p.value("Triangle") == "X" && p.value("Square") == "Y");
    p.go_to("Button layout");
    CHECK(p.says("ZR"));
    p.pad.model = "dualshock4", p.take();
    CHECK(p.value("Cross") == "Cross" && p.value("Select") == "Share");
    p.pad.model = "xbox", p.take();

    p.enter("Cross");
    CHECK(p.says("Press the button for: Cross"));
    p.press(square | gl); // two at once: one of them
    CHECK(common[Action::cross] == square && common[Action::square] == cross); // they have changed places
    CHECK(p.says("Square has A now."));
    p.enter("Cross"), p.press(cross);
    CHECK(common.buttons == platform::Layout{}.buttons);
    p.go_to("L1"), p.key("Right"), p.press(r1);
    CHECK(common[Action::l1] == (l1 | r1) && !common[Action::r1] && p.says("R1 has no button now.") && p.value("L1") == "LB or RB");
    p.go_to("R1");
    CHECK(p.value("R1") == "None");
    p.go_to("Cross"), p.key("Left");
    CHECK(p.says("Keep a button for Cross") && common[Action::cross] == cross);
    p.enter("Cross"), p.key("Escape");
    CHECK(p.menu.opened() && common[Action::cross] == cross && p.says("Picks a gadget"));
    p.key("Enter"), p.wait(9.8);
    CHECK(p.says("Press"));
    p.wait(0.4), p.press(square);
    CHECK(common[Action::cross] == cross);

    // One kind of controller only
    p.pad.model = "switch2", p.take();
    p.go_to("Layout for"), p.key("Right");
    CHECK(p.value("Layout for") == "Switch 2 Pro");
    p.go_to("Button layout"), p.key("Left"); // from "My own", with L1 and R1 as they are now
    CHECK(p.value("Button layout") == "Like modern games");
    const auto here = [&] { return p.menu.values.layout_for("switch2"); };
    CHECK(here()[Action::cross] == r2 && here()[Action::r2] == cross && here()[Action::r1] == r1 && common[Action::cross] == cross);
    p.key("Right");
    CHECK(p.value("Button layout") == "My own" && here().buttons == common.buttons && p.menu.values.model_buttons.empty());
    p.enter("Cross"), p.press(gr);
    p.go_to("Cross"), p.key("Right"), p.press(gl);
    CHECK(here()[Action::cross] == (gl | gr) && common[Action::cross] == cross && p.value("Cross") == "GL or GR");
    p.enter("Same as the others");
    CHECK(here().buttons == common.buttons && p.menu.values.model_buttons.empty() && p.chosen() == "Select"); // its own line has gone

    // The button for this menu
    p.pad.model = "dualsense";
    p.open({"Controls", "Controller buttons"});
    p.go_to("Layout for"), p.key("Left");
    CHECK(p.value("Layout for") == "All controllers");
    p.enter("Select"), p.press(touchpad);
    CHECK(p.menu.opened() && common[Action::select] == select && p.says("Touchpad opens this menu"));
    p.key("Escape"), p.enter("Menu button");
    CHECK(p.says("Press the button for: Menu button"));
    p.press(cross);
    CHECK(p.says("The game uses Cross for Cross") && p.menu.values.menu_button == "automatic");
    p.key("Enter"), p.press(mute);
    CHECK(p.menu.values.menu_button == "mute" && p.value("Menu button") == "Mute");
    p.key("Right");
    CHECK(p.menu.values.menu_button == "automatic");
    p.key("Right");
    CHECK(p.value("Menu button") == "Both sticks");
    p.key("Right");
    CHECK(p.menu.values.menu_button == "none");
    p.key("Up"), p.key("Up"), p.enter("Controller buttons"), p.enter("Select"), p.press(touchpad);
    CHECK(common[Action::select] == touchpad); // now it is free

    // What is chosen for all of them can leave a controller without Cross. The game gives that one the usual buttons, and its page says the same.
    p.enter("Cross"), p.press(touchpad);
    CHECK(common[Action::cross] == touchpad && p.value("Cross") == "Touchpad");
    p.pad.model = "xbox", p.take();
    p.go_to("Layout for"), p.key("Left");
    CHECK(p.value("Layout for") == "Xbox" && p.value("Cross") == "A" && p.value("Button layout") == "Usual");
    p.enter("L1"), p.press(l3);
    const auto game_has = [&] { return platform::usable(p.menu.values.layout_for("xbox"), "xbox"); };
    CHECK(game_has()[Action::cross] == cross && game_has()[Action::l1] == l3 && p.value("Cross") == "A" && p.value("L1") == "Left stick pressed");
    p.enter("Same as the others");
    CHECK(p.says("It has the same buttons as all others now.") && p.chosen() == "Select");
    CHECK(p.menu.values.model_buttons.empty() && p.value("Cross") == "A" && p.value("L1") == "LB");
    p.go_to("Button layout"), p.key("Right"), p.key("Right"); // what was there is not gone
    CHECK(p.value("Button layout") == "My own" && game_has()[Action::l1] == l3);
    p.enter("Same as the others");
    p.menu.values.model_buttons["xbox"] = {{Action::l1, l1 | r1}}; // chosen before that button for all of them
    p.enter("Same as the others");
    CHECK(p.menu.values.model_buttons.empty() && p.menu.changed() && p.chosen() == "Select");

    // The way out while a line waits: a controller has no Esc, and any of its buttons would be the answer.
    const auto shows = [&](std::string_view words) { return std::ranges::any_of(p.menu.draw().text, [&](const auto &text) { return text.words == words; }); };
    p.enter("L1");
    CHECK(p.value("L1") == "Press a button..." && shows("Esc   Cancel"));
    p.key("Escape"), p.go_to("L1"), p.press(cross);
    CHECK(p.value("L1") == "Press a button..." && shows("Wait: stays as it was") && !shows("Esc   Cancel"));
    p.wait(10.1);
    CHECK(p.value("L1") == "LB");

    // Nothing is free on it, so nobody is asked for a press that would be refused.
    p.open({"Controls"});
    p.menu.values.controller = {}, p.menu.values.menu_button = "automatic";
    p.enter("Menu button");
    CHECK(p.value("Menu button") == "Automatic" && p.sentence() == "The game uses every button of this controller. Both sticks, pressed for a second, open the menu.");
    p.key("Right");
    CHECK(p.menu.values.menu_button == "sticks" && p.says("Press both sticks for a second."));
    p.key("Right");
    CHECK(p.menu.values.menu_button == "none" && p.says("Only F1 opens the menu."));
    p.key("Enter");
    CHECK(p.value("Menu button") == "None" && p.sentence() == "The game uses every button of this controller. Only F1 opens the menu.");
}

// Left takes a button or a key away, and on the way up or down it is soon pressed by accident. So the first press only asks, and what the player needs stays.
void clearing()
{
    Player p;
    auto &values = p.menu.values;
    const auto usual = values.text();
    const auto asks = [&] { return p.sentence().starts_with("Press Left again"); };
    for (const char *const page : {"Controller buttons", "Keyboard"}) {
        const bool pad = page[0] == 'C';
        const std::string what = pad ? "button" : "key";
        p.open({"Controls", page});
        p.go_to("L2"), p.key("Left");
        CHECK(p.says("Press Left again to clear L2.") && values.text() == usual);
        p.key("Down"), p.key("Up");
        CHECK(!asks());
        p.key("Left");
        CHECK(asks() && values.text() == usual);
        p.wait(20), p.key("Left");
        CHECK(p.says("L2 has no " + what + " now.") && p.value("L2") == "None" && p.menu.changed());
        p.key("Left");
        CHECK(p.says("L2 has no " + what + "."));
        p.key("Enter"), pad ? p.press(l2) : p.key("U");
        values.keys = {};
        CHECK(values.text() == usual);
        for (const char *const name : {"Cross", "Circle", "Up", "Down", "Left", "Right", "Start"}) {
            p.go_to(name), p.key("Left"), p.key("Left");
            CHECK(p.says("Keep a " + what + " for " + name + " to use the game's menus.") && values.text() == usual);
        }

        p.go_to("L1"), p.hold(down); // on the way down, and the thumb slips
        CHECK(p.chosen() == "R1");
        p.press(left), p.press(left), p.press(right);
        CHECK(p.chosen() == "R1" && p.says("Jumps.") && values.text() == usual);
        p.let_go(down);
        p.pad.now.left = {128, 255}, p.take(), p.press(left), p.press(left);
        CHECK(p.chosen() == "L2" && !asks() && values.text() == usual);
        p.pad.now.left = {}, p.take();
        p.hold_key("Up"), p.key("Left"), p.key("Left"), p.let_go_key("Up");
        CHECK(p.chosen() == "R1" && !asks() && values.text() == usual);
        p.hold(left), p.wait(3), p.let_go(left); // nor does a long press answer its own question
        CHECK(asks() && values.text() == usual);
        p.key("Down");
        p.hold_key("Left");
        for (int i = 0; i < 9; ++i) p.take({.key = "Left", .repeated = true});
        p.let_go_key("Left");
        CHECK(asks() && values.text() == usual);
    }

    // The keyboard: nothing else may take the last key either.
    p.go_to("L1"), p.key("Right"), p.key("Enter"); // the usual one for Start
    CHECK(p.says("Keep a key for Start to use the game's menus.") && values.text() == usual);
    p.key("Enter"), p.key("Enter"); // but one for one they change places
    CHECK(values.keys[Action::start] == platform::KeyMap{}[Action::l1] && p.says("Start has Q now."));
    p.enter("Usual keys");
    CHECK(p.says("Press again to put every key back.") && values.text() != usual);
    p.key("Up"), p.key("Down");
    CHECK(!p.sentence().starts_with("Press again"));
    p.key("Enter"), p.key("Enter");
    CHECK(values.text() == usual && p.says("The usual keys are back, also for the port's menu and fast forward."));
}

void keys()
{
    Player p;
    auto &values = p.menu.values;
    p.open({"Controls", "Keyboard"});
    CHECK(p.value("R1") == "E or Space" && p.value("Walk slowly") == "Left Shift");
    p.enter("Cross");
    p.take({.key = "Enter", .repeated = true}); // the press that has begun it is still held
    CHECK(p.says("Press the key for: Cross"));
    p.key("M");
    CHECK(values.keys[Action::cross] == Keys{'M'});
    p.enter("Up"), p.key("W");
    CHECK(values.keys[Action::up] == Keys{'W'} && values.keys[Action::left_stick_up] == Keys{'T'} && p.says("Left stick up has T now."));
    p.enter("Down"), p.key("E"); // R1 has another one
    CHECK(values.keys[Action::down] == Keys{'E'} && p.value("R1") == "Space");
    p.go_to("Down"), p.key("Right"), p.key("Space");
    CHECK(p.value("Down") == "E or Space" && values.keys[Action::r1].empty());
    p.go_to("Down"), p.key("Enter"), p.key("F1");
    CHECK(p.menu.opened() && p.says("F1 opens this menu") && p.value("Down") == "E or Space");
    p.go_to("Down"), p.key("Enter"), p.key("Tab");
    CHECK(p.says("Tab is for fast forward"));
    p.key("Enter"), p.press(square);
    CHECK(p.says("Press the key")); // a controller has no keys
    p.press(circle);
    CHECK(p.menu.opened() && p.says("Turns the camera") && p.chosen() == "Down");
    p.key("Escape");
    p.enter("Menu key"), p.key("K");
    CHECK(values.menu_key == "K"); // Cross has M instead
    p.key("Left");
    CHECK(values.menu_key == "K" && p.says("needs a key"));
    p.key("Enter"), p.key("D");
    CHECK(values.menu_key == "K" && p.says("The game uses D for Left stick right"));
    p.key("Escape"), p.enter("Speed"), p.go_to("Fast forward"), p.key("Left"), p.key("Left");
    CHECK(values.speed_key.empty() && p.value("Fast forward") == "None" && p.says("Fast forward has no key now."));
    p.key("Enter"), p.key("K");
    CHECK(values.speed_key.empty() && p.says("K opens this menu"));
    p.key("Enter"), p.key("Left"); // the arrow is the right stick of the keyboard
    CHECK(values.speed_key.empty() && p.says("The game uses Left for Right stick left"));
    p.key("K");
    CHECK(!p.menu.opened());
    p.key("K"), p.enter("Controls"), p.enter("Keyboard"), p.enter("Usual keys"), p.key("Enter");
    CHECK(values.keys == platform::KeyMap{} && values.menu_key == "F1" && values.speed_key == "Tab");
}

// Hold an arrow to turn the volume up. Mute changes just once per press.
void held_switches()
{
    Player p;
    p.open({"Sound"});
    p.hold(right), p.wait(.46), p.let_go(right);
    CHECK(p.menu.values.volume == 90 && p.menu.changed());
    p.press(down), p.hold(right);
    CHECK(p.menu.values.mute && p.menu.changed());
    p.wait(.46), p.let_go(right);
    CHECK(p.menu.values.mute && !p.menu.changed());
    p.hold_key("Left"), p.take({.key = "Left", .repeated = true}), p.let_go_key("Left");
    CHECK(!p.menu.values.mute);
}

// Everything that can be changed, up and down to its end and back
void values()
{
    Player p("xbox");
    auto &values = p.menu.values;
    p.open({"Sound", "Volume"});
    CHECK(values.volume == 80 && !p.menu.changed()); // Enter does not turn a number
    p.key("Right");
    CHECK(values.volume == 85 && p.menu.changed() && !p.menu.changed());
    for (int i = 0; i < 30; ++i) p.key("Left");
    CHECK(values.volume == 0 && p.value("Volume") == "0%");
    values.volume = 33; // as the launcher may have set it
    p.key("Right");
    CHECK(values.volume == 35);
    values.volume = 33, p.key("Left");
    CHECK(values.volume == 30);

    p.open({"Controls"});
    CHECK(p.value("Trigger point") == "12%");
    std::set<unsigned> points;
    for (int i = 0; i < 60; ++i) p.key(i < 30 ? "Right" : "Left"), points.insert(values.trigger);
    CHECK(values.trigger == 1 && *points.rbegin() == 255 && points.contains(30) && points.size() == 26);

    p.open({"Picture"});
    values.width = 960, values.height = 720, p.menu.highest = 1010;
    CHECK(p.value("Window size") == "960 x 720");
    p.key("Right");
    CHECK(p.value("Window size") == "1120 x 840");
    for (int i = 0; i < 9; ++i) p.key("Right");
    CHECK(p.value("Window size") == "1347 x 1010"); // as large as the screen allows
    p.key("Left");
    CHECK(p.value("Window size") == "1280 x 960");
    p.menu.wide = true, p.key("Left");
    CHECK(p.value("Window size") == "1493 x 840");
    for (int i = 0; i < 9; ++i) p.key("Left");
    CHECK(p.value("Window size") == "427 x 240");
    p.menu.highest = 100, p.key("Right"); // a tiny screen
    CHECK(values.height == 240);
    CHECK(p.value("Detail") == "Auto" && p.value("Smoother ground") == "Off" && p.value("Television look") == "None" && p.value("Graphics card") == "Automatic");
    CHECK(p.value("Frames per second") == "60" && p.says("Restart to apply."));
    p.key("Left");
    CHECK(p.value("Frames per second") == "As on the PS2" && values.fps == "original");
    p.key("Left");
    CHECK(p.value("Frames per second") == "As fast as the screen" && values.fps == "screen");
    p.key("Right"), p.key("Right");
    p.go_to("Graphics card");
    p.menu.cards = {"Card one", "Card two", "Card two"};
    std::string seen;
    for (int i = 0; i < 4; ++i) p.key("Right"), seen += values.card + "|";
    CHECK(seen == "Card one|Card two||Card one|" && p.says("Restart to apply."));
    p.go_to("Smoother ground"), p.key("Left");
    CHECK(values.slanted && p.value("Smoother ground") == "On" && p.says("Takes effect when you resume."));
    p.go_to("See farther");
    CHECK(!values.see_farther && p.value("See farther") == "Original (PS2)" && p.says("original drawing distance"));
    p.key("Right");
    CHECK(values.see_farther && p.value("See farther") == "Full detail" && p.says("distant models"));
    p.key("Left");
    CHECK(!values.see_farther && p.value("See farther") == "Original (PS2)");
    p.key("Right");
    p.go_to("Detail"), p.key("Enter");
    CHECK(values.scale == 1 && p.value("Detail") == "1x" && p.says("1x matches the PS2") && p.says("Takes effect when you resume."));
    p.go_to("Brightness"), p.key("Right"), p.go_to("Television look"), p.key("Right");
    p.go_to("Back to the usual");
    CHECK(p.says("Sets See farther to Original (PS2)."));
    p.key("Enter");
    CHECK(p.says("Press again to put the picture back.") && values.brightness == 105 && values.slanted);
    p.key("Enter");
    CHECK(p.says("Picture settings restored.") && values.brightness == 100 && !values.slanted && !values.scale && values.television == "none");
    CHECK(!values.see_farther);
    CHECK(values.card == "Card one" && values.height == 240); // those are another thing

    p.open({"Speed"});
    CHECK(p.value("Practice speed") == "100%");
    p.key("Right");
    CHECK(p.menu.pace() == 100);
    for (const unsigned pace : {75u, 50u, 25u, 25u}) {
        p.key("Left");
        CHECK(p.menu.pace() == pace);
    }
    CHECK(p.value("Fast speed") == "2x" && p.value("Sound at other speeds") == "On");
    const auto sign = [&] {
        const auto text = p.menu.draw().text;
        return text.empty() ? std::string() : text[0].words;
    };
    p.key("F1");
    CHECK(sign() == "25%");
    for (const auto &[fast, pace, says] : {std::tuple{"2", 200u, "2x"}, {"4", 400u, "4x"}, {"unlimited", 0u, "Max"}}) {
        values.fast = fast;
        p.take({.fast = true});
        CHECK(p.menu.pace() == pace && sign() == says);
        p.take();
        CHECK(p.menu.pace() == 25);
    }
}

// Those settings have to be judged by the picture, so nothing else lies over it while such a line is chosen, and nothing makes it darker.
void over_the_picture()
{
    Player p;
    constexpr unsigned width = 960, height = 720;
    const auto whole = [&] { // the page: it makes the picture darker, and has a title
        const auto image = p.menu.draw(width, height);
        const bool dark = image.plates[0].area.width == width, title = std::ranges::any_of(image.text, [](const auto &text) { return text.words == "Picture"; });
        CHECK(dark == title);
        return dark;
    };
    const auto plate = [&] { return p.menu.draw(width, height).plates[1].area; }; // behind its shadow
    p.open({"Picture"});
    CHECK(whole());
    for (const char *const name : {"Brightness", "Contrast", "Color strength", "Television look"}) {
        p.go_to(name);
        for (int i = 0; i < 3; ++i, p.key("Right")) CHECK(!whole() && p.chosen() == name && plate().y > height * 0.6 && plate().y + plate().height <= height);
        const auto text = p.menu.draw(width, height).text;
        CHECK(std::ranges::count(text, renderer::Overlay::Align::left, &renderer::Overlay::Text::align) == 3); // the line, its sentence and the hint
        CHECK(!p.sentence().empty());
    }
    p.go_to("Kei's jacket fix");
    CHECK(p.says("Keeps his knees and undershirt from poking through in most poses. No change on the Japanese disc."));
    CHECK(whole());

    // With the mouse: the lines stay where they are as long as it only moves, and the arrow stays below it from click to click.
    p.menu.values.brightness = p.menu.values.contrast = 100;
    p.open({"Picture"}), p.wait(1);
    p.move("Detail"), p.move("Contrast");
    CHECK(p.chosen() == "Contrast" && whole());
    const auto arrow = p.place("›");
    for (const unsigned contrast : {105u, 110u, 115u}) {
        p.click(arrow);
        CHECK(p.menu.values.contrast == contrast && !whole() && p.place("›") == arrow && plate().y + plate().height <= height);
    }
    p.move({arrow.first - 1, arrow.second});
    CHECK(!whole());
    p.move({arrow.first, 20}); // to the others
    CHECK(whole() && p.chosen() == "Contrast");
    p.move("Smoother ground");
    CHECK(whole() && p.chosen() == "Smoother ground");
    p.move("Brightness"), p.click(p.place("‹"));
    CHECK(!whole() && p.menu.values.brightness == 95);
    const auto now = p.menu.draw(480, 200).plates[1].area; // the window has another size, and the plate is still inside
    CHECK(now.y + now.height <= 200);
    p.click("Esc   Back");
    CHECK(p.chosen() == "Picture");
}

// The page that says what each button does: headings that nobody can choose, and as many words in a line as it has room for.
void what_buttons_do()
{
    Player p;
    const auto text = [&](unsigned width, unsigned height) {
        std::set<std::string> all;
        for (const auto &line : p.menu.draw(width, height).text) all.insert(line.words);
        return all;
    };
    p.open({"Controls", "Controller buttons"});
    CHECK(text(960, 720).contains("In the game") && text(960, 720).contains("Your button"));
    p.go_to("R1");
    CHECK(text(960, 720).contains("R1 · Jumps") && text(960, 720).contains("L1 · Puts the camera behind you"));

    p.open({"Controls", "Keyboard"});
    p.go_to("Walk slowly");
    CHECK(text(960, 720).contains("Walk slowly · Moves the sticks halfway"));
    p.menu.values.text_size = 300;
    CHECK(text(960, 720).contains("Walk slowly") && !text(960, 720).contains("Walk slowly · Moves the sticks halfway")); // it stands below as well
    p.menu.values.text_size = 100;
    p.open({"Controls", "Keyboard"});
    CHECK(p.chosen() == "Left stick up"); // that is what a player with a keyboard looks for
    CHECK(text(960, 720).contains("In the game") && text(960, 720).contains("Your key") && text(960, 720).contains("1 / 26"));
    p.key("Up");
    CHECK(p.chosen() == "Usual keys" && text(960, 720).contains("26 / 26") && !text(960, 720).contains("Your key"));
    p.key("Down");
    CHECK(p.chosen() == "Left stick up" && text(960, 720).contains("Your key")); // back with it
    for (const char *const key : {"End", "Home"}) p.key(key);
    CHECK(p.chosen() == "Left stick up");
    p.key("Down"), p.hold(up), p.wait(2), p.let_go(up);
    CHECK(p.chosen() == "Left stick up"); // a long press stops there

    p.open({"Controls"}), p.key("Up");
    CHECK(p.chosen() == "Play in the background"); // hardly anybody needs it
    CHECK(p.value("Directional buttons") == "As usual");
    p.go_to("Stick response");
    CHECK(p.says("Try the sticks above. Movement inside the ring has no effect."));
    for (const char *const name : {"Swap sticks", "Directional buttons"}) {
        p.go_to(name);
        CHECK(p.says("White shows your sticks. Green shows what the game gets."));
    }
}

// The controller of the player goes while the game runs, because its battery is empty or its cable comes out. Until somebody can play on, the game stands still.
void lost()
{
    Player p;
    p.press(square), p.wait(40);
    CHECK(!p.menu.opened());
    p.connected = false, p.take();
    CHECK(p.menu.opened() && p.chosen() == "Go on" && p.says("Your controller is gone. Connect it again, take another one or use the keyboard."));
    p.wait(100);
    CHECK(p.menu.opened() && p.says("Your controller is gone."));
    p.connected = true, p.take();
    CHECK(p.menu.opened() && p.says("Back to the game.")); // in the moment that the player chooses
    p.press(cross);
    CHECK(!p.menu.opened() && p.notice().empty());
    p.connected = false, p.take(), p.key("F1"); // or without it
    CHECK(!p.menu.opened() && p.notice().empty());
    p.wait(5);
    CHECK(!p.menu.opened() && p.notice().empty()); // once each time

    // Nobody has touched it for a while: somebody plays with the keyboard, or watches a film.
    p.connected = true, p.take(), p.press(square), p.wait(61);
    p.connected = false, p.take();
    CHECK(!p.menu.opened() && p.notice().starts_with("Your controller is gone."));
    p.connected = true, p.take();
    CHECK(p.notice().empty());

    // Another one that is only there, or belongs to player 2, stops nobody.
    Menu two;
    platform::Device a{"a", "One", "xbox", "usb", 1, "", {}}, b{"b", "Two", "xbox", "radio", 2, "", {}};
    b.now.buttons = a.now.buttons = square;
    two.take({.devices = {a, b}}), two.take({.devices = {a}, .now = 1});
    CHECK(!two.opened() && two.draw().empty());
    a.player = 0, b.player = 1; // the player has taken the other one
    two.take({.devices = {a, b}, .now = 2}), two.take({.devices = {b}, .now = 3});
    CHECK(!two.opened() && two.draw().empty());
    two.take({.now = 4});
    CHECK(two.opened());
}

// A controller that was chosen and is not there
void missing()
{
    Player p;
    auto &values = p.menu.values;
    p.connected = false, values.player1 = "pad", p.wait(1.5);
    CHECK(p.notice().empty()); // it may need a moment at the start
    p.wait(1);
    CHECK(p.notice() == "Your chosen controller is not there. Any other one works too.");
    p.wait(6);
    CHECK(p.notice().empty()); // said once
    p.connected = true, p.wait(3);
    CHECK(p.notice().empty());
    p.focused = false, p.wait(3); // it is there, only nobody listens to it
    CHECK(p.notice().empty());
    p.focused = true, p.connected = false, p.take();
    CHECK(p.notice().starts_with("Your controller is gone."));
    p.wait(6);
    CHECK(p.notice().empty()); // and not in other words as well

    // What each choice means, in the menu
    p.open({"Controls"});
    CHECK(p.value("Player 1") == "Not connected" && p.says("Use another until it reconnects."));
    p.connected = true, p.take();
    CHECK(p.value("Player 1") == "Controller" && p.says("Use this controller. If it disconnects, you can use another."));
    p.key("Right");
    CHECK(values.player1 == "automatic" && p.value("Player 1") == "Automatic" && p.says("Now it is: Controller."));
    p.key("Right");
    CHECK(values.player1 == "none" && p.says("Only the keyboard. The controller goes to Player 2."));
    p.go_to("Player 2");
    CHECK(p.value("Player 2") == "Automatic" && p.sentence() == "Automatic picks the next controller you use.");
    p.key("Right");
    CHECK(values.player2 == "none" && p.sentence() == "No second player. Use this if your controller appears twice.");
    p.go_to("Player 1");
    CHECK(p.sentence() == "Only the keyboard.");
    values.player2 = "pad"; // each controller plays for one of them
    p.key("Right");
    CHECK(values.player1 == "automatic" && p.sentence() == "Automatic picks the first controller you use."); // not that one any more

    // Lost while the menu is open: the page shows it. Over the game it is only told if it is still so when the game goes on.
    values.player1 = "pad", values.player2 = "automatic";
    p.connected = false, p.wait(10);
    p.key("F1");
    CHECK(!p.menu.opened() && !p.notice().empty());
    p.connected = true, p.wait(6);
    CHECK(p.notice().empty());
    p.open({"Controls"});
    p.connected = false, p.wait(3);
    for (int i = 0; i < 4 && p.value("Player 1") != "Automatic"; ++i) p.key("Right");
    p.key("F1");
    CHECK(!p.menu.opened() && values.player1 == "automatic" && p.notice().empty());

    Menu two;
    platform::Device a{"a", "Pad", "xbox", "usb", 1, "", {}}, b{"b", "Pad", "xbox", "radio", 2, "", {}}, spare{"a", "Pad", "xbox", "radio", 0, "a", {}};
    two.values.player1 = "a", two.values.player2 = "b";
    two.take({.devices = {a, spare, b}, .key = "F1"});
    for (int i = 0; i < 3; ++i) two.take({.devices = {a, spare, b}, .key = "Down"});
    two.take({.devices = {a, spare, b}, .key = "Enter"});
    const auto image = two.draw();
    for (const auto words : {"1: Pad", "2: Pad"}) // the number first, for the end of a long name can be missing
        CHECK(std::ranges::count(image.text, words, &renderer::Overlay::Text::words) == 1);
    CHECK(std::ranges::count(image.text, "3: Pad", &renderer::Overlay::Text::words) == 0);
}

// All lines of all pages, one after the other
template <class See> void walk(Player &p, See see)
{
    for (const auto &page : pages) {
        p.open(page);
        std::set<std::string> lines;
        for (;; p.key("Down")) {
            if (!lines.insert(p.chosen()).second) break;
            see();
        }
    }
}

void words()
{
    Player p;
    p.menu.version = "1.2.3";
    std::set<std::string> all;
    std::size_t lines = 0;
    walk(p, [&] {
        ++lines;
        const auto sentence = p.sentence();
        CHECK(sentence.size() > 5 && sentence.size() < 130 && sentence.ends_with('.') && sentence.find("  ") == sentence.npos);
        for (const auto &text : p.menu.draw().text) all.insert(text.words);
    });
    // Every setting has its line somewhere: two of them share the one for the size of the window. Seven pages, two ways on, and what has no setting of its own.
    CHECK(lines == platform::setting_words().size() - 1 + 8 + 2 + 1 + 1 + 1 + 2 + 1 + 4);
    for (const auto &text : all) {
        const bool plain = text.find('_') == text.npos && (text[0] < 'a' || text[0] > 'z');
        if (!plain) std::printf("not for a player: %s\n", text.c_str());
        CHECK(plain);
    }
}

ae3::mods::List mods_in_this_start()
{
    using Setting = ae3::mods::Setting;
    ae3::mods::List list;
    auto &first = list.on.emplace_back();
    first.name = "Sharp signs", first.version = "1.0.0", first.about = "Signs are easier to read.";
    auto &mod = list.on.emplace_back();
    mod.id = "camera-stick", mod.name = "Modern camera", mod.version = "1.2.0", mod.is_ours = true;
    auto &speed = mod.settings.emplace_back();
    speed.name = "Speed", speed.kind = Setting::Kind::choice, speed.group = "Movement";
    speed.choices = {"slow", "fast"}, speed.choice_names = {"Slow", "Fast"}, speed.value = "fast";
    auto &height = mod.settings.emplace_back();
    height.name = "Height", height.kind = Setting::Kind::number, height.group = "Movement", height.value = 1.5;
    auto &follow = mod.settings.emplace_back();
    follow.name = "Follow", follow.group = "View", follow.value = false, follow.about = "Turn when the player turns.";
    list.left_out.push_back({"old", "Old costumes", {ae3::mods::Why::disc, "It is for the Japanese disc, and yours is American."}});
    return list;
}

ae3::mods::List mods_of_the_port()
{
    ae3::mods::List list;
    for (const auto *name : {"New Game Plus", "Modern camera", "Cheats"}) {
        auto &mod = list.on.emplace_back();
        mod.name = name, mod.is_ours = true;
        mod.settings.emplace_back().name = "One setting";
    }
    list.on.front().about = "Adds a second story to the main menu: the whole game with everything the makers cut, restored and finished. New Game stays the original.";
    list.on[1].about = "Look around with the right stick. R1 jumps, R2 uses your gadget.";
    list.on[2].about = "No damage, endless lives, all gadgets and more. Has its own saves.";
    list.on.front().from_disc.emplace().what = "Four cut rooms (pirate harbor, fishing village, vent tunnel, twins' room)";
    return list;
}

ae3::mods::Candidates on_the_page(const ae3::mods::List &list)
{
    ae3::mods::Candidates choices;
    choices.problem = list.problem;
    for (const auto &mod : list.on) {
        auto &one = choices.all.emplace_back();
        one.mod = mod, one.on = true;
        one.mod.sum = std::string(64, '1'); // this fixture describes mods already checked and running
    }
    for (const auto &out : list.left_out) {
        auto &one = choices.all.emplace_back();
        one.mod.name = out.name, one.on = true, one.misfit = out.because;
    }
    return choices;
}

void mods()
{
    Player p;
    p.open({"Mods"});
    CHECK(p.chosen() == "No mods here");
    auto list = mods_in_this_start();
    p.menu.mods = &list;
    p.menu.available = on_the_page(list);
    p.open({"Mods"});
    CHECK(p.value("Sharp signs") == "On  1.0.0" && p.sentence() == list.on[0].about);
    CHECK(p.value("Modern camera") == "On");
    CHECK(p.value("Old costumes") == "Left out" && p.sentence() == list.left_out[0].because.sentence);
    p.enter("Modern camera");
    CHECK(p.chosen() == "Play with it" && p.value("Speed") == "Fast");
    const auto image = p.menu.draw();
    const auto count = [&](std::string_view words) { return std::ranges::count_if(image.text, [&](const auto &line) { return line.words == words; }); };
    CHECK(count("Movement") == 1 && count("View") == 1 && count("2 / 4") == 1);
    p.press(down);
    CHECK(p.value("Height") == "1.5");
    p.press(down);
    CHECK(p.chosen() == "Follow" && p.says("Turn when") && p.value("Follow") == "Off");
    p.press(circle);
    CHECK(p.chosen() == "Modern camera");
    p.key("Escape");
    CHECK(p.chosen() == "Mods");
    p.open({"Controls"});
    p.go_to("Modern camera");
    CHECK(p.says("on"));
    p.key("F1");
    list = {};
    list.problem = "The list of mods cannot be read, so no mod runs.";
    p.menu.available = on_the_page(list);
    p.open({"Mods"});
    CHECK(p.sentence() == list.problem);
}

void mods_by_controller()
{
    const Folder folder;
    ae3::mods::Wish wish;
    wish.players = folder.path / "mine";
    wish.ours = folder.path / "port/mods";
    wish.release = "SCUS_975.01";
    folder.write("port/manifest.json", R"({"files":[{"path":"mods/new-game-plus/mod.json"}]})");
    folder.write("port/mods/new-game-plus/mod.json", R"json({
        "format":1, "game":"ape-escape-3", "version":"1.0.0", "id":"new-game-plus", "name":"New Game Plus",
        "about":"A story of its own.", "changes":"mode",
        "from_disc":{"disc":"jp","files":["stage/travel_c"],"what":"Four cut rooms (pirate harbor, fishing village, vent tunnel, twins' room)"},
        "settings":[{"key":"more","group":"Your new story","kind":"tick","name":"More","usual":true,
                     "from_disc":true,"about":"Additional rooms."},
                    {"key":"time","kind":"number","name":"Time","from":0,"to":1,"step":0.1,"usual":0.2},
                    {"key":"tool","kind":"choice","name":"Tool","choices":[["one","Net"],["two","Club"]],"usual":"one"}]})json");
    folder.write("mine/another/mod.json", R"({"format":1,"game":"ape-escape-3","version":"1.2.3","id":"another","name":"Another","changes":"mode"})");
    folder.write("mine/another/code/test.o", "data");
    const auto file = wish.players / "list.json";
    const auto running = ae3::mods::read_list(wish);
    Player p;
    p.menu.mod_folders = &wish, p.menu.mods = &running;
    p.press(touchpad);
    for (int i = 0; i < 5; ++i) p.press(down);
    p.press(cross);
    CHECK(p.chosen() == "New Game Plus" && p.value("New Game Plus") == "Off" && !std::filesystem::exists(file));
    const auto &from = *p.menu.available.all[0].mod.from_disc;
    CHECK(p.sentence() == "A story of its own.");
    CHECK(p.below_sentence() == "Not included without the Japanese disc: " + from.what + ". Everything else works with the disc you have.");
    p.press(cross);
    CHECK(p.chosen() == "Play with it" && p.says("A story of its own."));
    p.press(cross);
    CHECK(p.value("Play with it") == "On" && running.on.empty() && !p.menu.changed());
    p.press(down);
    CHECK(p.chosen() == "Japanese disc" && p.value("Japanese disc") == "Missing" && p.says("Four cut rooms"));
    p.press(down);
    CHECK(p.sentence() == "Not included without the Japanese disc: Four cut rooms (pirate harbor, fishing village, vent tunnel, twins' room). Everything else works with the disc you have.");
    p.hold(right), p.wait(.46), p.let_go(right);
    CHECK(p.chosen() == "More" && p.value("More") == "Off");
    p.press(down), p.press(right);
    CHECK(p.value("Time") == "0.3");
    p.press(down), p.press(right);
    CHECK(p.value("Tool") == "Club");
    const auto next = ae3::mods::read_list(wish);
    CHECK(next.on.size() == 1 && next.on.front().changes == ae3::mods::Changes::mode);
    CHECK(next.on[0].setting("time")->text() == "0.3" && next.on[0].setting("tool")->text() == "two" && !next.on[0].setting("more")->number());
    p.pad.now.left = {128, 255}, p.take();
    CHECK(p.chosen() == "Start again now");
    p.press(cross), p.wait(1);
    p.pad.now.left = {}, p.take();
    CHECK(p.chosen() == "Go back" && p.says("Everything since your last save is lost."));
    p.press(cross);
    CHECK(!p.menu.start_again() && p.chosen() == "Start again now");
    p.press(circle);
    CHECK(p.chosen() == "New Game Plus");
    p.press(down), p.press(cross), p.press(cross);
    CHECK(p.says("Open-Ape") && p.value("Play with it") == "Off" && ae3::mods::read_list(wish).left_out.empty());
    p.press(down);
    CHECK(p.chosen() == "Code sum" && p.sentence() == "another = " + p.menu.available.all[1].mod.code_sum);
    p.press(circle), p.press(down);
    CHECK(p.chosen() == "Start again now");
    p.press(cross), p.press(down), p.press(cross);
    CHECK(p.menu.start_again() && !p.menu.opened());
    Player mouse;
    mouse.menu.mod_folders = &wish, mouse.menu.mods = &next;
    for (const auto state : {ae3::mods::DiscState::own, ae3::mods::DiscState::here}) {
        wish.second_disc = [state](const ae3::mods::FromDisc &) { return ae3::mods::SecondDisc{state}; };
        mouse.open({"Mods"});
        CHECK(mouse.sentence() == "A story of its own.");
        CHECK(mouse.below_sentence() == "With your Japanese disc: " + from.what + ".");
    }
    mouse.enter("New Game Plus"), mouse.go_to("More");
    CHECK(mouse.sentence() == "With your Japanese disc: " + from.what + ".");
    mouse.key("Escape");
    mouse.menu.available.all[0].mod.from_disc->disc.damaged = {0};
    CHECK(mouse.sentence() == "A story of its own." && mouse.below_sentence().find("damaged") != std::string::npos);
    mouse.click("New Game Plus"), mouse.click("Play with it");
    CHECK(mouse.value("Play with it") == "Off" && ae3::mods::read_list(wish).on.empty());
    mouse.key("Enter");
    CHECK(mouse.value("Play with it") == "On");
    folder.write("mine/list.json", "{");
    mouse.key("Left");
    CHECK(mouse.says("was not saved") && mouse.value("Play with it") == "On" && content(file) == "{");
}

// A mod has stopped the game twice, so this start goes without all of them. The page still has them, and there the player switches that one off.
void start_without_mods()
{
    const Folder folder;
    ae3::mods::Wish wish;
    wish.players = folder.path / "mine";
    wish.ours = folder.path / "port/mods";
    wish.release = "SCUS_975.01";
    wish.on = false;
    folder.write("mine/another/mod.json", R"({"format":1,"game":"ape-escape-3","version":"1.2.3","id":"another","name":"Another"})");
    folder.write("mine/list.json", R"({"format":1,"mods":[{"id":"another","on":true}]})");
    const auto running = ae3::mods::read_list(wish);
    Player p;
    p.menu.mod_folders = &wish, p.menu.mods = &running;
    p.open({"Mods"});
    p.go_to("Playing without mods");
    CHECK(running.on.empty() && p.value("Another") == "On  1.2.3");
    p.enter("Another"), p.key("Enter");
    CHECK(p.value("Play with it") == "Off" && p.says("Your changes take effect the next time you start the game."));
    p.go_to("Start again now");
    wish.on = true;
    CHECK(ae3::mods::read_list(wish).on.empty() && ae3::mods::read_list(wish).left_out.empty());
}

void next_mods()
{
    const Folder folder;
    ae3::mods::Wish wish;
    wish.players = folder.path / "mine";
    wish.ours = folder.path / "port/mods";
    const auto add = [&](const std::string &id, const std::string &more = "") {
        folder.write("port/mods/" + id + "/mod.json", R"({"format":1,"game":"ape-escape-3","version":"1.0.0","id":")" + id + R"(","name":")" + id + "\"" + more + "}");
    };
    add("top", R"(,"needs":[{"id":"base"}])");
    add("base");
    add("other", R"(,"not_with":["top"])");
    folder.write("port/manifest.json", R"({"files":[{"path":"mods/top/mod.json"},{"path":"mods/base/mod.json"},{"path":"mods/other/mod.json"}]})");
    folder.write("mine/list.json", R"({"format":1,"mods":[{"id":"top","on":true},{"id":"base"},{"id":"other","on":true}]})");
    wish.on = false;
    const auto running = ae3::mods::read_list(wish);
    Player p;
    p.menu.mod_folders = &wish, p.menu.mods = &running;
    p.open({"Mods"});
    p.go_to("Playing without mods");
    CHECK(p.value("top") == "Left out" && p.sentence().find("needs base") != std::string::npos);
    CHECK(p.value("other") == "On");
    p.enter("base"), p.press(cross), p.press(circle);
    CHECK(p.value("top") == "On" && p.value("other") == "Left out");
    CHECK(p.sentence().find("with top") != std::string::npos && running.on.empty());
    p.enter("top"), p.press(cross), p.press(circle);
    CHECK(p.value("other") == "On");
}

void sizes()
{
    Player p;
    for (unsigned size = 100; size <= 300; size += 50) {
        p.menu.values.text_size = size;
        p.open({"Controls", "Keyboard"});
        for (const auto width : {1u, 160u, 480u, 640u, 1280u, 3840u})
            for (const auto height : {1u, 120u, 360u, 720u, 2160u}) {
                p.key("Down");
                const auto image = p.menu.draw(width, height);
                CHECK(!image.empty());
                for (const auto &t : image.text) CHECK(t.x + t.width <= width + 1 && t.y + t.room <= height + 1);
            }
        const auto inside = [&](unsigned width, unsigned height) {
            for (const auto &t : p.menu.draw(width, height).text) CHECK(t.x + t.width <= width + 1 && t.y + t.room <= height + 1);
        };
        p.open({"Picture", "Brightness"}), inside(960, 720), inside(480, 640); // only that line
        p.key("F1"), p.menu.say(p.menu.way_in()), inside(960, 720), inside(480, 640);
    }
    CHECK(p.menu.draw(0, 720).empty() && p.menu.draw(960, 0).empty());
}

// Somebody who presses everything. The settings always stay such that the game can be played, and the file says the same as the menu.
void anything()
{
    std::mt19937 dice(19);
    Player p;
    p.menu.cards = {"Card one", "Card two"};
    const char *names[]{"Up", "Down", "Left", "Right", "Enter", "Escape", "Down", "Down", "Enter", "Right", "Tab", "F1", "W", "E", "Space", "K", "F7", "LeftShift"};
    const char *models[]{"dualsense", "xbox", "switch2", "dualshock4", "other"};
    for (unsigned i = 0; i < 60000; ++i) {
        const auto roll = dice() % 100;
        if (roll < 55) p.key(names[dice() % std::size(names)]);
        else if (roll < 80) p.pad.now.buttons ^= 1u << dice() % 22, p.take();
        else if (roll < 85) p.pad.now.left = {std::uint8_t(dice()), std::uint8_t(dice())}, p.take();
        else if (roll < 86) p.pad.model = models[dice() % std::size(models)], p.pad.now = {}, p.take();
        else if (roll < 87) p.connected = !p.connected, p.take();
        else if (roll < 97) p.take({.click = dice() % 3 == 0, .moved = true, .x = int(dice() % 960), .y = int(dice() % 720), .wheel = int(dice() % 5) * 60 - 120});
        else if (roll < 98) p.wait(1);
        else p.menu.highest = 200 + dice() % 2000, p.menu.wide = dice() % 2;
        if (i % 20) continue;
        const auto &v = p.menu.values;
        CHECK(!p.menu.draw(320 + dice() % 1000, 240 + dice() % 1000).empty() || !p.menu.opened());
        CHECK(platform::problem_of(v.controller).empty() && !v.menu_key.empty() && v.menu_key != v.speed_key);
        for (const auto &word : platform::setting_words())
            if (word.kind == "keys" && word.required) CHECK(!v.keys[std::get<Action>(word.member)].empty());
        for (const auto &[model, overrides] : v.model_buttons) CHECK(!overrides.empty() && platform::problem_of(v.layout_for(model), model).empty());
        if (i % 1000) continue;
        const auto again = platform::Settings::read(v.text());
        CHECK(again.complaints.empty() && again.text() == v.text());
    }
}

// Draws with the processor, on nobody's screen.
class Paper {
public:
    Paper(unsigned width, unsigned height) : w(width), h(height)
    {
        D3D11_TEXTURE2D_DESC form{w, h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &target)));
        CHECK(SUCCEEDED(device->CreateRenderTargetView(target.Get(), nullptr, &view)));
        form.BindFlags = 0, form.Usage = D3D11_USAGE_STAGING, form.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &copy)));
    }
    unsigned draw(const renderer::Overlay &image)
    {
        const float background[]{.21f, .45f, .56f, 1};
        context()->ClearRenderTargetView(view.Get(), background);
        static renderer::OverlayPainter painter(device.Get());
        return painter.draw(image, view.Get());
    }
    void keep(const std::filesystem::path &file)
    {
        const auto how = context();
        how->CopyResource(copy.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE bytes{};
        CHECK(SUCCEEDED(how->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &bytes)));
        renderer::Image result{w, h, std::vector<std::uint8_t>(std::size_t{w} * h * 4)};
        for (unsigned y = 0; y < h; ++y)
            std::memcpy(&result.rgba[std::size_t{y} * w * 4], static_cast<const std::uint8_t *>(bytes.pData) + std::size_t{y} * bytes.RowPitch, std::size_t{w} * 4);
        how->Unmap(copy.Get(), 0);
        write_png(file.string(), result);
    }

private:
    template <class T> using Pointer = Microsoft::WRL::ComPtr<T>;
    static inline const Pointer<ID3D11Device> device = renderer::make_best_device(false, renderer::processor);
    Pointer<ID3D11DeviceContext> context()
    {
        Pointer<ID3D11DeviceContext> found;
        device->GetImmediateContext(&found);
        return found;
    }
    unsigned w, h;
    Pointer<ID3D11Texture2D> target, copy;
    Pointer<ID3D11RenderTargetView> view;
};

// Every line of every page: nothing that a player reads loses its end, also with large letters.
void nothing_is_cut()
{
    std::set<std::string> cut;
    struct Size { unsigned w, h, text; };
    for (const auto &[w, h, text] : {Size{960, 720, 100}, Size{960, 720, 200}, Size{640, 480, 300}, Size{480, 360, 100}, Size{480, 360, 300}, Size{1920, 540, 150}, Size{400, 700, 100}, Size{1280, 720, 300}}) {
        Paper paper(w, h);
        Player p;
        p.menu.version = "0.1.4";
        p.menu.cards = {"NVIDIA GeForce RTX 4080 SUPER"};
        p.menu.values.card = p.menu.cards[0];
        p.menu.values.text_size = text;
        p.pad.name = "DualSense Wireless Controller", p.menu.values.player1 = "pad";
        const auto see = [&] {
            const auto image = p.menu.draw(w, h);
            if (!paper.draw(image)) return;
            for (const auto &line : image.text)
                if (paper.draw({{}, {line}}) && cut.insert(line.words).second) std::printf("cut at %u x %u with %u %%: %s\n", w, h, text, line.words.c_str());
        };
        walk(p, see);
        auto ours = mods_of_the_port();
        p.menu.available = on_the_page(ours);
        p.open({"Mods"});
        for (const auto &mod : ours.on) {
            p.go_to(mod.name), see();
            CHECK(p.sentence() == mod.about);
            CHECK(p.below_sentence().empty() == !mod.from_disc);
        }
        p.enter("New Game Plus"), see(), p.key("Down"), see(), p.key("Escape");
        p.menu.available.all.front().mod.from_disc->disc.state = ae3::mods::DiscState::here;
        see();
        auto list = mods_in_this_start();
        list.on[0].name = "Another view of the forest";
        list.on[1].settings[0].choice_names[1] = "Only when I hold R2 and move the right stick";
        list.on[1].settings[2].name = "Dancing prince and princess at Saru-mon's Castle";
        p.menu.mods = &list;
        p.menu.available = on_the_page(list);
        p.open({"Mods"}), see(), p.key("Down"), see(), p.key("Down"), see(), p.key("Down"), see();
        p.enter("Modern camera"), see(), p.key("Down"), see(), p.key("Down"), see();
        p.key("F1");
        p.menu.mods = nullptr;
        p.open({"Controls", "Keyboard", "Right stick right"});
        see();
        p.key("F1"), see(); // "F1 opens this menu. Choose another key."
        p.key("Left"), see(), p.key("Left"), see();
        p.enter("Usual keys"), see(), p.key("Enter"), see();
        p.go_to("Circle"), p.key("Left"), see();
        p.open({"Controls", "Controller buttons", "Right"}), see();
        p.key("Escape"), p.press(right), see(), p.press(left), see(); // held by somebody without a keyboard
        p.wait(11), p.go_to("Right"), p.press(left), see();
        p.pad.model = "xbox", p.menu.values.controller[Action::l3] = l3 | r1, p.menu.values.controller[Action::r1] = 0;
        p.take(), p.go_to("L3"), see();
        p.open({"Controls", "Menu button"}), see();
        p.key("F1");
        p.wait(1), p.connected = false, p.take(), see();
        CHECK(p.menu.opened());
        p.key("F1");
        for (const char *const button : {"automatic", "sticks", "l3"}) p.menu.values.menu_button = button, p.menu.say(p.menu.way_in()), see();
        p.menu.say("Going on from last time: 100%"), see();
        p.menu.say("Press a button to go on."), see();
        p.menu.say("Your controller is gone. Connect it again, take another one or use the keyboard."), see();
        p.menu.say("Your changes could not be saved. They count until you leave the game."), see();
        p.menu.say("Your chosen controller is not there. Any other one works too."), see();
        p.menu.say("\"Smoother ground\" is too much for your graphics card, so it is off now."), see();
    }
    CHECK(cut.empty());
}

void pictures(const std::filesystem::path &folder, const std::filesystem::path &mods)
{
    std::filesystem::create_directories(folder);
    struct Size { unsigned w, h, text; };
    for (const auto &[w, h, text] : {Size{960, 720, 100}, Size{1280, 720, 100}, Size{1680, 720, 150}, Size{1920, 540, 100}, Size{480, 360, 100}, Size{480, 360, 300}}) {
        Paper paper(w, h);
        Player p;
        p.menu.version = "0.1.4";
        p.menu.values.text_size = text;
        p.pad.now.left = {187, 174}, p.pad.now.right = {84, 58};
        const auto keep = [&](const char *name) {
            (void)paper.draw(p.menu.draw(w, h));
            paper.keep(folder / (std::to_string(w) + (w == 480 && text == 100 ? "-small-" : "-") + name + ".png"));
        };
        const auto page = [&](const char *name, const Way &way) { p.open(way), keep(name); };
        page("go-on", {}), page("picture", {"Picture"}), page("sound", {"Sound"}), page("controls", {"Controls"}), page("speed", {"Speed"});
        page("no-mods", {"Mods"});
        if (!mods.empty()) { // an unpacked port: make choices in a fresh player folder
            const Folder player;
            ae3::mods::Wish wish;
            wish.ours = mods, wish.players = player.path / "mods", wish.release = "SCUS_975.01";
            p.menu.mod_folders = &wish;
            p.open({"Mods"}), p.press(down), keep("camera-mod"), p.press(down), keep("cheats-mod");
            p.press(up), p.press(up), keep("own-mods");
            p.press(cross), p.press(cross), p.press(down), keep("rooms");
            p.press(down), p.press(right), keep("story");
            p.press(circle), p.press(up), p.press(cross), keep("restart");
            p.press(circle);
            wish.release = "SCPS_150.96";
            p.open({"Mods"}), p.press(down), p.press(up), keep("with-disc");
            p.menu.mod_folders = nullptr;
        }
        const auto list = mods_in_this_start();
        p.menu.mods = &list;
        p.menu.available = on_the_page(list);
        page("mods", {"Mods"}), p.go_to("Old costumes"), keep("left-out");
        p.enter("Modern camera"), keep("mod-settings");
        p.key("F1");
        p.menu.mods = nullptr;
        page("about", {"About"}), page("keyboard", {"Controls", "Keyboard"}), page("buttons", {"Controls", "Controller buttons"});
        p.go_to("R1"), keep("jump");
        p.press(cross), keep("press");
        p.press(touchpad), keep("refused");
        p.key("Left"), keep("clear");
        p.open({"Controls", "Keyboard"}), p.enter("Usual keys"), keep("usual-keys");
        p.open({"Picture"}), p.go_to("Brightness"), keep("brightness");
        p.go_to("Detail"), keep("detail");
        p.go_to("Graphics card"), keep("next-start");
        p.go_to("Kei's jacket fix"), keep("jacket");
        p.open({"Controls"}), p.go_to("Menu button"), keep("menu-button");
        p.key("F1");
        p.menu.say(p.menu.way_in(), 10), keep("way-in");
        p.menu.say("Your chosen controller is not there. Any other one works too."), keep("notice");
        p.wait(6), p.take({.fast = true}), keep("fast");
        p.take(), p.connected = false, p.take(), keep("gone");
    }
}

} // namespace

int main(int argc, char **argv)
{
    presses();
    way_in();
    close_by_controller();
    controller_hints();
    fresh_answer();
    stick_preview();
    direct_preview();
    navigation();
    second_time();
    canceled_back();
    translated_buttons();
    mouse();
    double_clicks();
    buttons();
    clearing();
    keys();
    held_switches();
    values();
    over_the_picture();
    what_buttons_do();
    lost();
    missing();
    words();
    mods();
    mods_by_controller();
    start_without_mods();
    next_mods();
    sizes();
    anything();
    nothing_is_cut();
    if (argc >= 2) pictures(argv[1], argc >= 3 ? argv[2] : "");
}
