#include "extra_pictures.h"
#include "screen_parts.h"

#include "display.h"
#include "hardware.h"
#include "log.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ae3 {

void Screen::ExtraPictures::start(const Options &options)
{
    if (options.jumps && options.player && options.player->fps != "60" && options.player->fps != "original") {
        if (options.player->fps != "screen") limit = static_cast<unsigned>(std::stoul(options.player->fps));
        between = std::make_unique<Between>(*options.jumps, p.drawing, options.hidden);
        between->observe(options.hidden || p.game.presenter_now()->refresh() < 1.0 / 60);
    }
}

void Screen::ExtraPictures::report() const
{
    if (extras)
        tell("Between: %llu extra pictures at %.3f ms each on the drawing thread", static_cast<unsigned long long>(extras), extra_time * 1000 / extras);
    if (measured)
        tell("Between: %llu card measurements at %.3f ms each", static_cast<unsigned long long>(measured), extra_card * 1000 / measured);
}

void Screen::ExtraPictures::queue()
{
    // With only a midpoint, wait for the true picture's own signal. It
    // tells us which refresh really took it even if it just missed one.
    p.card.presenter->queue_extras(!p.options.hidden && !extra_failed && p.both.refresh < 1.0/170 &&
                              (!limit || limit >= 180) && !extra_rate.limited(newest));
}

void Screen::ExtraPictures::true_picture()
{
    waits = saved && p.card.presenter->waited() > 0.0003 ? waits + 1 : 0;
    unused = saved ? 0 : unused + 1;
    if (unused == 1800) p.card.backend->drop_replay(); // the game may need their room
}

void Screen::ExtraPictures::plan(Screen &screen, std::uint64_t field, renderer::Form form, bool shows, bool late, const renderer::Overlay &overlay)
{
    // If the game itself has fallen behind, stop even collecting notes
    // for a while. The ordinary 60 Hz path can then catch up.
    if ((gives_up.exchange(false) || late) && between->observing()) {
        under_load();
        pause = field < retry_at + static_cast<std::uint64_t>(5 / p.field) ? std::min(pause * 3, 120.0) : 1;
        retry_at = field + static_cast<std::uint64_t>(pause / p.field);
    }
    const bool fast = !extra_failed && (p.options.hidden || (field >= retry_at && p.both.refresh < 1.0 / 60 &&
                      p.game.pace == 100 && !p.game.way_to_player && !p.window.window().minimized()));
    if (between->observing()) {
        newest = field;
        DrawingThread::Show extra;
        const auto test = [&](std::uint64_t next) { return !p.options.pictures.empty() && next % p.options.every == 0 && next >= p.options.from; };
        auto plan = p.options.hidden ? renderer::Pacer::Pictures{std::clamp((limit + 30)/60, 2u, 4u), 4, p.field/4} :
                                      p.game.pacer.pictures(p.game.due_since, p.both.refresh, limit);
        if (!p.options.hidden) extra_rate.limit(plan, field);
        if (fast && (p.options.hidden ? test(field + 1) : shows) && !late && plan.count > 1 && (hardware.picture_registers()[0] & 3)) {
            for (unsigned i = p.options.hidden ? 0 : 1; i < plan.count + p.options.hidden; ++i)
                extra.shares.push_back(plan.share(i));
            auto next = p.options.hidden ? p.options.pictures / ("field-" + std::to_string(1'000'001 + field).substr(1) + ".png") : std::filesystem::path{};
            extra.draw = [this, r = hardware.picture_registers(), second = screen.second_half(true), field, form, next, plan, overlay](const DrawingThread::Replay &replay) {
                draw_between(replay, r, second, form, next, plan, overlay, field);
            };
        }
        if (fast && (p.options.hidden ? test(field + 2) : !late)) extra.next = [this, field] { save_for_extras(field + 1); };
        graphics.post([this, fast, extra = std::move(extra)]() mutable { between->finish(std::move(extra), !fast); });
    }
    between->observe(fast);
}

void Screen::ExtraPictures::tried_one(bool got_some)
{
    without += !got_some;
    if (++tried < trial) return;
    if (without > trial / 2) gives_up = true;
    tried = without = 0;
}

void Screen::ExtraPictures::under_load()
{
    if (!warned.exchange(true)) tell("Some pictures between steps were left out to keep the game at its usual speed");
}

void Screen::ExtraPictures::leave_out(const std::exception &problem)
{
    tell("The extra pictures have been left out: %s", problem.what());
    p.card.backend->drop_replay();
    test_load.reset();
    if (++failures == 3 || dynamic_cast<const renderer::NoRoom *>(&problem))
        extra_failed = true;
    else
        gives_up = true; // once more after a pause, with new copies
}

void Screen::ExtraPictures::save_for_extras(std::uint64_t number)
{
    saved = false;
    if (!p.card.backend || extra_failed || p.window.window().minimized()) return;
    if (!p.options.hidden && (newest > number || (p.card.card_fields && p.card.card_now * 2 > p.field))) {
        tried_one(false);
        return under_load();
    }
    try {
        const auto start = renderer::Presenter::now();
        p.card.backend->for_replay(p.options.hidden);
        saved_cost = renderer::Presenter::now() - start;
        saved = true;
    } catch (const std::exception &problem) {
        leave_out(problem);
    }
}

void Screen::ExtraPictures::draw_between(const DrawingThread::Replay &replay, const std::array<std::uint64_t, 15> &r,
                  bool second, renderer::Form shape, const std::filesystem::path &file,
                  renderer::Pacer::Pictures plan, const renderer::Overlay &overlay, std::uint64_t number)
{
    // fit_scale or a new device between the save and this call drops the copy.
    if (!std::exchange(saved, false) || !p.card.backend || !p.card.backend->replay() || p.window.window().minimized()) return;
    // After a hitch everything is seen one refresh later, and each picture waits for the one before from then on. Without any for one field the queue is empty again.
    if (!p.options.hidden && waits >= 12) {
        waits = 0;
        return;
    }
    const auto before = extras;
    const unsigned wanted = plan.count;
    try {
        auto display = renderer::decode_display({r[0], r[2], r[7], r[8], r[9], r[10], p.options.pal});
        display.second_field = second;
        auto &base = *p.card.backend->replay();
        const auto sent = renderer::Presenter::now();
        // The true picture is seen from the next refresh on, one in between so many refreshes later as its slot says. The screen shows each for one refresh at
        // least, in their order. So only where a slot stays free there is something to wait for.
        double seen = plan.since + std::ceil((sent - plan.since) / std::max(plan.refresh, 1e-6) + 0.02) * plan.refresh;
        // With two places, a delayed picture can otherwise keep a whole
        // train of its successors one refresh late. Leave the last slot
        // free in that case so the next true picture starts on time.
        const auto latest = [&](unsigned slot) {
            const double until = seen + (slot - 0.05) * plan.refresh;
            if (!p.card.presenter->two_places() || plan.count < 3 || slot + 1 != plan.slots) return until;
            return std::min(until, plan.since + (plan.slots - 0.05) * plan.refresh);
        };
        if (!p.options.hidden) {
            const auto cost = std::max(estimate, p.card.card_fields ? p.card.card_now : 0.0);
            while (plan.count > 1 && plan.count * cost > p.field) {
                under_load();
                --plan.count;
            }
        }
        const unsigned last = p.options.hidden ? plan.count : plan.count - 1;
        unsigned previous = 0;
        for (unsigned i = p.options.hidden ? 0 : 1; i <= last; ++i) {
            if (!p.options.hidden && number != newest) {
                under_load();
                break;
            }
            const auto start = renderer::Presenter::now();
            const unsigned slot = plan.slot(i);
            if (!p.options.hidden && start + estimate >= latest(slot)) {
                under_load();
                continue;
            }
            if (p.options.hidden) {
                if (!test_load) test_load.emplace();
                test_load->work_begins(p.card.presenter->device());
            }
            // The last pass may overwrite the saved starting state. At 120 Hz
            // that is the only pass, so only one private set is needed.
            auto &copy = i == last ? base : base.for_replay();
            replay(copy, plan.share(i));
            const auto took = renderer::Presenter::now() - start;
            if (!p.options.hidden) {
                // Creating the targets or waking up late once is a poor
                // estimate for the next hundred pictures. Each actual
                // pass still has its own deadline, including the first.
                estimate += 0.2 * (std::min(took, p.field / 2) - estimate);
                bool waited = false;
                const bool room = number == newest && p.card.presenter->room_for_extra(0, latest(slot) + (i == 1 ? plan.refresh : 0), &waited);
                if (room && i == 1 && waited && renderer::Presenter::now() > seen + 0.5 * plan.refresh)
                    seen += plan.refresh; // the card was not done in time for that refresh, so all of them come one later
                if (!room || number != newest || !p.card.presenter->room_for_extra(slot > previous + 1 ? seen + (slot - 0.85) * plan.refresh : 0, latest(slot)) || number != newest) {
                    under_load();
                    continue;
                }
            } else {
                test_load->work_ends();
                const auto sample = test_load->field_ends(p.card.presenter->device(), {.scale = p.card.scale});
                if (sample.scale && sample.seconds >= 0) ++measured, extra_card += sample.seconds;
            }
            extra_time += took + (i == last ? saved_cost : 0);
            ++extras;
            const auto surface = p.card.presenter->begin(shape);
            if (p.options.hidden) {
                copy.capture(display, surface.view, surface.picture);
                const auto name = !i ? "-start" : i == last ? "-end" : i*2 == last ? "-half" : "-" + std::to_string(i);
                p.keep(p.card.presenter->device(), surface.texture, file.parent_path() / (file.stem().string() + name + ".png"), false);
            } else {
                copy.show_again(display, surface.view, surface.picture, p.card.look);
                p.card.paint(overlay, surface.view);
                p.card.presenter->present();
                previous = slot;
            }
        }
    } catch (const std::exception &problem) {
        leave_out(problem);
    }
    if (!p.options.hidden) {
        extra_rate.shown(number, wanted, static_cast<unsigned>(extras - before));
        tried_one(extras > before);
    }
}

} // namespace ae3
