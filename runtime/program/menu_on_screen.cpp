#include "screen_parts.h"

#include "hardware.h"
#include "log.h"
#include "speed.h"

#include <utility>

namespace ae3 {

constexpr const char *unsaved = "Your changes could not be saved. They count until you leave the game.";

// What the menu has just changed, as far as it counts at once
void Screen::apply_menu()
{
    Parts &p = *parts_;
    // A warning only covers the edits the player has already seen.
    p.game.told_unsaved = false;
    auto &was = *p.options.player;
    const auto &s = p.game.menu.values;
    if (s.scale != was.scale)
        graphics.post([&p, scale = s.scale] { p.drawing.later([&p, scale] { p.card.requested = scale; }); });
    if (s.television != was.television || s.brightness != was.brightness || s.colour != was.colour || s.contrast != was.contrast)
        set_look({s.brightness, s.contrast, s.colour, renderer::television_look(s.television)});
    if (s.show_speed != was.show_speed) {
        p.game.show_speed = s.show_speed;
        if (!s.show_speed) p.window.set_title(Parts::title);
    }
    p.window.resize(was, s);
    was = s;
}

void Screen::set_speed(unsigned percent)
{
    Parts &p = *parts_;
    if (percent != p.game.pace) {
        p.game.pace = percent;
        p.game.pacer.restart();
        if (percent) p.game.pacer.set_speed(percent);
        p.game.next_show = p.game.told = 0;
        p.game.due = 1;
        if (percent) tell("Requested speed: %u %%", percent);
        else tell("Requested speed: as fast as possible");
    }
    if (p.options.sound_speed) p.options.sound_speed(percent);
}

void Screen::look_at_menu()
{
    Parts &p = *parts_;
    // A stalled controller read is only current as of the start of this poll.
    const auto sampled = platform::seconds();
    auto input = p.options.menu_input();
    if (!p.options.hidden) {
        input.now = sampled;
        p.window.poll(input, p.game.menu.values);
    }
    if (!p.game.menu.replaying) // otherwise it stays noted until the player has the game
        if (const auto full = p.window.toggled()) p.game.menu.values.full_screen = p.options.player->full_screen = *full;
    // The overlay may have failed during this poll. End capture before handing over another press.
    if (p.game.menu.opened() && !p.both.paints) p.game.menu.close();
    p.game.menu.take(input);
}

void Screen::menu_hints()
{
    Parts &p = *parts_;
    if (p.game.file.failed() && p.game.by_player) {
        p.game.told_unsaved = true;
        p.game.menu.say(unsaved);
    }
    // Both also in the file, or every start would say this again.
    if (p.both.refuses_slanted.exchange(false)) {
        const auto before = *p.options.player;
        p.game.menu.values.slanted = p.options.player->slanted = false;
        const bool farther = before.see_farther;
        // The refusal may predate a change made while F1 was open.
        // Reset the display copy as well as the menu and saved options.
        set_scenery(false, false);
        p.game.menu.values.see_farther = p.options.player->see_farther = false;
        p.game.file.save(before, *p.options.player);
        p.game.menu.say(farther ? "The graphics card ran out of room. See farther and Smoother ground are off."
                                            : "\"Smoother ground\" is too much for your graphics card, so it is off now.");
    }
    if (p.game.menu.values.menu_hint && !p.options.menu_file.empty()) {
        const auto before = *p.options.player;
        p.game.menu.values.menu_hint = p.options.player->menu_hint = false;
        p.game.file.save(before, *p.options.player);
        p.game.menu.say(p.game.menu.way_in(), 10);
    }
    if (p.game.menu.values.mods_hint && !p.options.menu_file.empty() && p.options.at_title && p.options.at_title()) {
        const auto before = *p.options.player;
        p.game.menu.values.mods_hint = p.options.player->mods_hint = false;
        p.game.file.save(before, *p.options.player);
        if (const auto how = p.game.menu.way_in(); !how.empty()) p.game.menu.say("Mods: " + how, 10);
    }
}

bool Screen::same_menu_picture()
{
    const auto picture = parts_->both.menu_picture.load();
    const auto previous = std::exchange(parts_->last_menu_picture, picture);
    return picture != 0 && picture == previous;
}

// In every field. While the menu is open, the game stands still here: between two of its fields, so that it cannot notice.
void Screen::wait_for_menu()
{
    Parts &p = *parts_;
    p.game.menu.replaying = static_cast<bool>(p.game.way_to_player);
    look_at_menu();
    if (!p.game.menu.replaying) menu_hints();
    if (!p.game.menu.opened()) {
        if (!p.game.menu.replaying && p.game.menu.pace() != p.game.pace) set_speed(p.game.menu.pace());
        return;
    }
    speed.menu(true);
    p.both.waits_for_player = true; // the watchdog knows this wait
    if (p.options.menu_pause) p.options.menu_pause(true);
    const double from = renderer::Presenter::now();
    auto &player = *p.options.player;
    p.window.menu(true, player);
    if (!p.game.menu.replaying) {
        const auto [size, highest] = p.window.sizes(); // the player may have dragged its frame
        player.width = p.game.menu.values.width = size.first;
        player.height = p.game.menu.values.height = size.second;
        p.game.menu.wide = p.game.form == renderer::Form::wide;
        p.game.menu.highest = highest;
    }
    const auto before = player; // the rest is what the player changes here, and that goes into the file
    for (double next = 0; (p.game.menu.opened() || p.game.menu.holds()) && !closed();) {
        if (const double now = renderer::Presenter::now(); now >= next) {
            next = now + 1.0 / 60;
            // A slow card can be busy at every watchdog check. Only the same request can be stuck.
            p.both.menu_picture = p.game.asked_count + 1;
            const auto &window = p.window.window();
            show_later([this, registers = hardware.picture_registers(), second = second_half(), form = p.game.form,
                        overlay = p.game.menu.draw(window.width(), window.height())] { draw(true, false, registers, second, form, {}, overlay, true); });
            wait_for_all_but(1); // never a queue of them
            p.both.menu_picture = 0;
        }
        if (!p.options.hidden) Sleep(5);
        look_at_menu();
        if (!p.game.menu.replaying && p.game.menu.changed()) apply_menu();
        if (!p.both.paints) p.game.menu.close(); // the player would press buttons for a menu that nobody sees
    }
    if (!p.game.menu.replaying) {
        if (player.slanted != before.slanted || player.see_farther != before.see_farther)
            set_scenery(player.slanted, player.see_farther);
        p.game.by_player = true;
        p.game.file.save(before, player);
    }
    p.window.menu(false, player);
    // The next start reads its settings from the file. What is not in there would be gone without a word.
    if ((p.game.menu.start_again() || p.game.menu.closing()) && !p.game.menu.replaying && !p.game.told_unsaved && !p.game.file.written()) {
        p.game.menu.stay();
        p.game.told_unsaved = true;
        p.game.menu.say(unsaved);
    }
    if (p.game.menu.start_again()) p.both.start_again = true;
    if (p.game.menu.closing()) p.both.closing = true;
    if (p.options.menu_pause && !p.both.start_again) p.options.menu_pause(false);
    if (!p.game.menu.replaying) set_speed(p.game.menu.pace());
    p.both.waits_for_player = false;
    p.game.pacer.restart();
    p.game.due = 1;
    p.game.told = 0;
    speed.menu(false);
    const double pause = renderer::Presenter::now() - from;
    p.game.began += pause; // this field has not taken longer because of it
    const auto field = static_cast<unsigned long long>(hardware.fields());
    if (p.options.hidden) tell("Menu opened at field %llu", field);
    else tell("The menu was open at field %llu, for %.1f s", field, pause);
}

} // namespace ae3
