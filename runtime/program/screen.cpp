#include "screen_parts.h"

#include "hardware.h"
#include "log.h"
#include "memory.h"
#include "speed.h"

#include "display.h"
#include "oddities.h" // common/
#include "png.h"
#include "vector_programs.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ae3 {
namespace {

using Microsoft::WRL::ComPtr;

renderer::Image read_back(ID3D11Device *device, ID3D11Texture2D *texture)
{
    D3D11_TEXTURE2D_DESC form;
    texture->GetDesc(&form);
    form.Usage = D3D11_USAGE_STAGING;
    form.BindFlags = form.MiscFlags = 0;
    form.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    ComPtr<ID3D11Texture2D> copy;
    D3D11_MAPPED_SUBRESOURCE bytes;
    const auto fails = [device](const char *why) {
        if (device->GetDeviceRemovedReason() != S_OK)
            throw renderer::DeviceLost(why);
        throw std::runtime_error(why);
    };
    if (FAILED(device->CreateTexture2D(&form, nullptr, &copy)))
        fails("the graphics card has no memory for a copy of the picture");
    context->CopyResource(copy.Get(), texture);
    {
        renderer::DrawingStep waiting(renderer::DrawingCost::idle);
        if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &bytes)))
            fails("the picture cannot be read back from the graphics card");
    }
    renderer::Image image{form.Width, form.Height, std::vector<std::uint8_t>(std::size_t{form.Width} * form.Height * 4)};
    for (std::uint32_t y = 0; y < form.Height; y++)
        std::memcpy(&image.rgba[std::size_t{y} * form.Width * 4], static_cast<const std::uint8_t *>(bytes.pData) + std::size_t{y} * bytes.RowPitch, form.Width * 4);
    context->Unmap(copy.Get(), 0);
    for (std::size_t i = 3; i < image.rgba.size(); i += 4)
        image.rgba[i] = 255;
    return image;
}

// Half as large in both directions: a picture that the player has marked does not need 30 MB.
renderer::Image half(const renderer::Image &of)
{
    renderer::Image to{of.width / 2, of.height / 2, {}};
    to.rgba.resize(std::size_t{to.width} * to.height * 4);
    const std::size_t row = std::size_t{of.width} * 4;
    for (std::size_t y = 0; y < to.height; y++)
        for (std::size_t x = 0; x < std::size_t{to.width} * 4; x++) {
            const std::uint8_t *from = &of.rgba[y * 2 * row + x / 4 * 8 + x % 4];
            to.rgba[y * to.width * 4 + x] = static_cast<std::uint8_t>((from[0] + from[4] + from[row] + from[row + 4] + 2) / 4);
        }
    return to;
}

} // namespace

// A picture that cannot be kept, for example on a full disk, is no reason to end a game.
void Screen::Parts::keep(ID3D11Device *device, ID3D11Texture2D *texture, const std::filesystem::path &file, bool smaller)
{
    try {
        const auto image = read_back(device, texture);
        write_png(file.string(), smaller && image.height > 900 ? half(image) : image);
    } catch (const renderer::DeviceLost &) {
        throw;
    } catch (const std::exception &problem) {
        odd("has a picture that cannot be kept: " + std::string(problem.what()));
    }
}

namespace {
std::wstring wide(const std::string &utf8)
{
    std::wstring text(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), text.data(), static_cast<int>(text.size()));
    return text;
}

} // namespace

Screen::Parts::Parts(const Options &o)
    : options(o), owner(std::make_shared<WindowThread>(renderer::Window::Options{Parts::title, o.width, o.height, o.hidden}, o.full_screen)),
      window(*owner)
{
    window.menu(false, game.menu.values);
}

Screen::Parts::Game::Game(Parts &parts)
    : p(parts), show_speed(p.options.show_speed), way_to_player(p.options.way_to_player), pacer(p.field),
      menu(p.options.player ? *p.options.player : platform::Settings{}), file(p.options.menu_file)
{
    menu.version = p.options.version;
    menu.mods = p.options.mods;
    menu.mod_folders = p.options.mod_folders;
}

std::shared_ptr<renderer::Presenter> Screen::Parts::Game::presenter_now() const
{
    const std::lock_guard hold(p.both.lock);
    return p.card.presenter;
}

Screen::Parts::~Parts()
{
    try {
        drawing.run([this] { drawing.around = {}, drawing.rests = {}, card.load.forget(), card.ink.reset(), card.backend.reset(), card.presenter.reset(); });
    } catch (const std::exception &) {
    }
}

Screen::Screen(const Options &options) : parts_(std::make_unique<Parts>(options))
{
    if (!options.pictures.empty())
        std::filesystem::create_directories(options.pictures);
    double setup = 0;
    parts_->drawing.run([this, &setup] {
        const double start = renderer::Presenter::now();
        parts_->card.make_device(false);
        setup = renderer::Presenter::now() - start;
        renderer::DrawingStep::finish(); // device setup precedes the first picture
        speed.watch_drawing();
        parts_->drawing.around = [&p = *parts_](bool begins) {
            if (p.card.backend)
                begins ? p.card.load.work_begins(p.card.presenter->device()) : p.card.load.work_ends();
        };
        parts_->drawing.rests = [&p = *parts_] { p.card.load.no_more_work(); };
    });
    if (!options.hidden && setup >= 0.050)
        tell("The graphics device took %.2f ms to start", setup * 1000);
    graphics.use(parts_->drawing, [jacket = options.kei_jacket](std::span<std::uint8_t> data, renderer::Packets &packets) {
        return std::make_unique<renderer::VectorPrograms>(std::span<const std::uint8_t>(), data, packets, jacket);
    }, false); // with a thread: field() calls reach()
    parts_->extra.start(options);
    if (options.see_farther && options.jumps) parts_->distance.start(*options.jumps);
    if (parts_->distance.active()) tell("See farther on at field 0");
    if (options.drew_farther) options.drew_farther(0, parts_->distance.active());
    hardware.on_field([this] { field(); });
}
Screen::~Screen()
{
    hardware.on_field({});
    // Problems of the last field: no other field has come to hear of them
    const auto said = [](const std::function<void()> &work) {
        try {
            work();
        } catch (const std::exception &problem) {
            tell("The last lists could not be drawn: %s", problem.what());
        }
    };
    said([] {
        if (const auto problem = graphics.settle()) // no list draws from here on
            std::rethrow_exception(problem);
    });
    said([this] {
        parts_->drawing.run([] {}); // all the last picture's commands have finished
        collect_times(parts_->game.asked_count, true);
    });
    parts_->extra.report();
    if (const Parts &p = *parts_; p.card.card_fields)
        tell("The graphics card has worked %.2f ms for a field, the longest %.1f, at the end with %u times the game's resolution", p.card.card_time / static_cast<double>(p.card.card_fields) * 1000,
             p.card.card_longest * 1000, p.card.scale);
}

void Screen::stop_observing()
{
    parts_->distance.stop();
    if (parts_->extra.between) parts_->extra.between->observe(false);
}
bool Screen::closed() const { return parts_->window.closed() || parts_->both.closing || start_again(); }
bool Screen::start_again() const { return parts_->both.start_again; }
std::shared_ptr<void> Screen::keep_window() const { return parts_->owner; }
// Put a change between the same lists as the pictures, without waiting for the drawing thread.
void Screen::set_look(const renderer::Look &look)
{
    graphics.post([&p = *parts_, look] { p.drawing.later([&p, look] { p.card.look = look; }); });
}
void Screen::set_scenery(bool slanted, bool farther)
{
    // Change the scene observer on the game thread. Queue the matching
    // display change between the same two lists as a change of detail.
    auto &p = *parts_;
    const bool was_active = p.distance.active();
    p.game.asked_farther = farther;
    if (!farther) p.distance.stop();
    else if (p.options.jumps && !p.distance.active()) p.distance.start(*p.options.jumps);
    if (was_active != p.distance.active())
        tell("See farther %s at field %llu", p.distance.active() ? "on" : "off", hardware.fields());
    graphics.post([&p, slanted, farther] {
        p.drawing.later([&p, slanted, farther] {
            p.card.slanted = slanted;
            p.card.farther = farther;
            if (p.card.backend)
                p.card.backend->set_slanted(slanted ? Card::finest_ground : 0, farther);
        });
    });
}
void Screen::on_drawing_thread(std::function<void()> work)
{
    graphics.wait();
    parts_->drawing.run(std::move(work));
}
bool Screen::looks_for_card() const { return parts_->both.looks_for_card; }
bool Screen::waits_for_player() const { return parts_->both.waits_for_player; }
void Screen::say(const std::string &text) { parts_->window.set_notice(wide(text)); }

// On the drawing thread. The registers say which part of the memory is shown: PMODE, SMODE1, SMODE2, SRFSH, SYNCH1, SYNCH2, SYNCV, DISPFB1, DISPLAY1,
// DISPFB2, DISPLAY2. All of it by value: the game's thread is in the next field already. `late`: when this one began, the next was due as well.
// `again`: a picture under the menu, while the game stands still. This is no field, so nothing may count it or judge the card by it.
void Screen::draw(bool shows, bool late, const std::array<std::uint64_t, 15> &r, bool second_field, renderer::Form form,
                  const std::filesystem::path &file, const renderer::Overlay &overlay, bool again)
{
    Parts &p = *parts_;
    if (!p.card.backend) // no device could be made, and the game's thread is about to hear of it
        return;
    p.card.drawn_form = form;
    const bool saves = !file.empty(), minimized = p.window.window().minimized();
    if (again && minimized)
        return;
    try {
        p.card.check();
        const auto done = again ? renderer::Direct3D11::Counts{} : p.card.backend->take_counts();
        p.both.read_backs += done.read_backs;
        const auto end_of_field = [&] { // the card gets no further behind, also where nothing is shown
            const auto earlier = p.card.load.field_ends(p.card.presenter->device(), {.scale = again ? 0 : p.card.scale, .draws = done.draws, .late = late, .seen = !minimized});
            if (earlier.scale && earlier.seconds >= 0) {
                p.card.card_time += earlier.seconds, p.card.card_fields++, p.card.card_now = earlier.seconds;
                p.card.card_longest = std::max(p.card.card_longest, earlier.seconds);
            }
            if (p.card.requested)
                return;
            p.card.fineness.pictures(p.extra.between ? renderer::ExtraRate::budget(p.both.refresh, p.extra.limit) : 1);
            p.card.fineness.done(earlier);
            if (again)
                return;
            p.card.fineness.ends(done.draws, p.card.wanted, !minimized);
            if (p.card.fineness.most() > p.card.scale && !minimized) // now, while there is nothing to draw: the next field can be the first of a stage
                p.card.fit_scale();
        };
        if (!shows || (minimized && !saves)) {
            p.card.backend->not_shown();
            return end_of_field();
        }
        p.card.load.work_ends(); // from here on the card may have to wait for the screen, and that says nothing about how fast it is
        if (!again) // a coarser or finer picture has to be drawn by the game first
            p.card.fit_scale();
        if (p.extra.between) p.extra.queue();
        const auto surface = p.card.presenter->begin(form);
        if (!again) {
            p.both.reserve.waited(p.card.presenter->waited(), p.card.card_now, p.both.refresh);
            if (p.extra.between) p.extra.true_picture();
        }
        if (r[0] & 3) { // a circuit is switched on: before the game's first picture there is nothing to show
            auto display = renderer::decode_display({r[0], r[2], r[7], r[8], r[9], r[10], p.options.pal});
            display.second_field = second_field;
            if (saves) {
                p.card.backend->capture(display, surface.view, surface.picture);
                p.keep(p.card.presenter->device(), surface.texture, file, file.parent_path() == p.options.marks);
            }
            if (saves && p.card.can_show_capture())
                p.card.backend->not_shown(); // the clean picture is already on the surface
            else if (again)
                p.card.backend->show_again(display, surface.view, surface.picture, p.card.look);
            else
                p.card.backend->show(display, surface.view, surface.picture, p.card.look);
            if (const std::string problem = p.card.backend->slanted_problem(); !problem.empty()) {
                p.card.slanted = p.card.farther = false; // keep the fallback through changes of resolution
                p.both.refuses_slanted = true;
                tell("The card could not keep the extra picture for display: %s", problem.c_str());
            }
        }
        else if (saves) // the black screen before the first picture
            p.keep(p.card.presenter->device(), surface.texture, file, file.parent_path() == p.options.marks);
        p.card.paint(overlay, surface.view);
        p.card.presenter->present(p.options.hidden);
        if (!p.options.hidden && !std::exchange(p.card.shown, true))
            p.window.show();
        end_of_field();
    } catch (const renderer::DeviceLost &problem) {
        tell("The graphics card is gone (%s). It is looked for again", problem.what());
        p.card.begin_again();
    } catch (const std::exception &problem) {
        p.card.recover(problem);
    }
}

// Behind all that the lists so far draw
void Screen::show_later(std::function<void()> work, unsigned mark)
{
    Parts &p = *parts_;
    Parts::Game::Asked &place = p.game.asked[p.game.asked_count++ % p.game.asked.size()];
    place.field = hardware.fields();
    place.mark = mark;
    place.ticket = graphics.post([&p, &place, work = std::move(work)] {
        place.work = p.drawing.later([&p, work] {
            work();
            if (p.card.backend) {
                const auto t = p.card.backend->textures_kept();
                renderer::DrawingStep::textures({t.number, t.bytes, t.made, t.dropped, true});
            }
            p.both.done_count++;
        }, &place.cost);
    });
}

// Until at most so many pictures are not on their way
void Screen::wait_for_all_but(std::size_t pictures)
{
    Parts &p = *parts_;
    if (p.game.asked_count <= pictures)
        return;
    const Parts::Game::Asked &place = p.game.asked[(p.game.asked_count - pictures - 1) % p.game.asked.size()];
    speed.waiting_for("picture lists");
    graphics.reach(place.ticket);
    speed.step("picture lists");
    speed.waiting_for("previous picture");
    p.drawing.wait_for(place.work);
    speed.step("previous picture");
    collect_times(p.game.asked_count - pictures);
}

// Each completed picture is read only after the wait for that work or a
// later one. A change of queue depth can collect zero or two at once.
void Screen::collect_times(std::uint64_t through, bool final)
{
    auto &game = parts_->game;
    while (game.collected < through) {
        const auto &place = game.asked[game.collected++ % game.asked.size()];
        speed.drawing(place.field, place.cost, final || game.collected != through, place.mark);
    }
}

void Screen::set_title(const wchar_t *more) { parts_->window.set_title(std::wstring(Parts::title) + L" - " + more); }

void Screen::wait_for_player()
{
    Parts &p = *parts_;
    set_title(L"press a button to go on");
    p.both.waits_for_player = true;
    bool let_go = false; // a button that is held already does not count
    while (!let_go || !p.options.pressed()) {
        let_go = let_go || !p.options.pressed();
        if (p.window.closed())
            throw std::runtime_error("the window has been closed");
        Sleep(5);
    }
    p.both.waits_for_player = false;
    p.game.menu.say({}, 0);
    p.window.set_title(Parts::title);
    p.game.pacer.restart();
}

bool Screen::second_half(bool next) const
{
    const auto film = parts_->options.second_half_of_film ? parts_->options.second_half_of_film(next) : std::nullopt;
    return film.value_or(((hardware.fields() + next) & 1) != 0);
}

void Screen::field()
{
    Parts &p = *parts_;
    speed.field_ends();
    speed.other_threads(graphics.drawing_time(), p.drawing.time(), p.both.read_backs);
    const std::uint64_t field = hardware.fields();
    // The lists of the field before have to be done now. In every field, also where none is shown, because here the game hears of messages from
    // vector programs: that must not depend on how fast this PC is.
    speed.waiting_for("previous lists");
    graphics.reach(p.game.field_end);
    speed.step("previous lists");
    hardware.take_messages();
    p.game.field_end = graphics.posted();
    if (p.extra.between && p.extra.between->observing()) p.extra.between->next_field();
    std::filesystem::path file; // for the picture, if this one is kept
    if (!p.options.pictures.empty() && field % p.options.every == 0 && field >= p.options.from) {
        file = p.options.pictures / ("field-" + std::to_string(1'000'000 + field).substr(1) + ".png");
        tell("Picture %s", file.filename().string().c_str());
    }
    unsigned mark = 0;
    if (const unsigned marks = p.window.marks; marks != p.game.marks) {
        mark = marks;
        p.game.marks = marks;
        tell("The player has marked this moment: number %u, field %llu", marks, static_cast<unsigned long long>(field));
        if (!p.options.marks.empty() && file.empty())
            file = p.options.marks / ("mark-" + std::to_string(marks) + "-field-" + std::to_string(field) + ".png");
    }
    const bool saves = !file.empty();
    // 1 stands for "Widescreen". Then the game shows more at the sides, in as many columns, and counts on a television that makes the picture 16:9.
    const bool is_wide = p.options.screen_size && *at<const std::uint32_t>(p.options.screen_size) == 1;
    const auto form = is_wide ? renderer::Form::wide : renderer::Form::normal;
    if (form != std::exchange(p.game.form, form)) {
        p.window.set_form(form);
        tell("The picture is %s now, as the game is set", form == renderer::Form::wide ? "16:9" : "4:3");
    }
    speed.waiting_for("menu and controllers");
    if (p.options.menu_input)
        wait_for_menu();
    speed.step("menu and controllers");
    if (p.options.recorded_distance && p.options.player) {
        const auto &player = *p.options.player;
        const bool farther = p.options.recorded_distance(field, player.see_farther);
        if (farther != p.game.asked_farther) set_scenery(player.slanted, farther);
        if (p.options.drew_farther) p.options.drew_farther(field, p.distance.active());
    }
    if (closed())
        throw std::runtime_error("the window has been closed");
    if (p.options.lose_card_at && field == p.options.lose_card_at)
        p.both.loses = true;
    bool late = false;
    const auto end = [&](bool shows) {
        auto overlay = shows ? p.game.menu.draw(p.window.window().width(), p.window.window().height()) : renderer::Overlay{};
        if (p.extra.between) p.extra.plan(*this, field, form, shows, late, overlay);
        show_later([this, shows, late, registers = hardware.picture_registers(), second = second_half(), form, file, overlay = std::move(overlay)] {
            draw(shows, late, registers, second, form, file, overlay, false);
        }, std::exchange(mark, 0u));
    };
    if (p.options.hidden) {
        end(saves);
        wait_for_all_but(2);
        speed.shown();
        return speed.field_starts();
    }
    if (p.game.way_to_player) {
        const double way = p.game.way_to_player();
        if (way < 1) {
            if (field % 64 == 0) {
                const int percent = static_cast<int>(way * 100 + 0.5);
                wchar_t text[64];
                swprintf_s(text, L"going on from last time: %d %%", percent);
                set_title(text);
                p.game.menu.say("Going on from last time: " + std::to_string(percent) + "%"); // in full screen nobody sees the title
            }
            end(field % 8 == 0 || saves); // a picture now and then
            wait_for_all_but(1);
            speed.shown();
            return speed.field_starts();
        }
        p.game.way_to_player = {};
        p.game.menu.say("Press a button to go on.");
        end(true);
        wait_for_all_but(0);
        speed.menu(true);
        wait_for_player();
        speed.menu(false);
        p.window.menu(false, p.game.menu.values); // no key from the automatic replay counts here
    }
    // A pointer to the presenter is kept only for a moment: while there is one, a new device gets no swap chain for the window.
    speed.waiting_for("display lookup");
    double refresh = p.field;
    if (const auto presenter = p.game.presenter_now()) {
        if (p.window.screens_changed.exchange(false))
            presenter->screens_changed();
        p.both.refresh = refresh = presenter->refresh();
    }
    speed.step("display lookup");
    if (p.both.new_device.exchange(false))
        p.game.pacer.restart();
    if (p.game.due)
        p.game.due--;
    const bool fast = !p.game.pace || p.game.pace > 100; // then a PC may well be behind, and that is no reason for a coarser picture
    late = !fast && p.game.due && refresh < 1.02 * p.field * 100 / p.game.pace;
    const double done = renderer::Presenter::now();
    // The last of the fields that are due, and where that never comes, because this PC cannot run the game so fast, still 30 pictures in a second
    const bool wanted = fast ? (p.game.pace && !p.game.due) || done >= p.game.next_show :
                               p.game.pacer.shows(p.game.due, refresh, p.both.done_count != p.game.asked_count, done - p.game.due_since, done - p.game.began);
    // Its word is asked for in any case: what it has said while there were pictures in between is about their waits, and must not count afterwards
    const bool shows = saves || (wanted && (!p.both.reserve.takes_one() || (p.extra.between && p.extra.between->observing())));
    if (shows) p.game.next_show = done + (p.game.pace ? std::max(refresh, 1. / 30) : refresh);
    speed.waiting_for("plan and queue");
    end(shows);
    speed.step("plan and queue");
    wait_for_all_but(1);
    speed.shown(shows, late);
    speed.waiting_for("refresh wait");
    while (p.game.pace && !p.game.due) {
        if (p.window.closed())
            throw std::runtime_error("the window has been closed");
        try {
            if (const auto presenter = p.game.presenter_now()) {
                const double start = renderer::Presenter::now();
                p.game.due_since = presenter->wait_for_refresh(false);
                const double elapsed = renderer::Presenter::now() - start;
                if (elapsed >= 0.050) {
                    tell("Field %llu waited %.2f ms for refresh", static_cast<unsigned long long>(field), elapsed * 1000);
                    speed.refresh_delay(field, elapsed * 1000);
                }
                p.game.due = p.game.pacer.due(p.game.due_since, refresh);
                continue;
            }
        } catch (const renderer::DeviceLost &) { // the drawing thread notices as well, at its next picture
        }
        constexpr double step = 0.005; // a new device is being made. Until then a clock keeps the game at its speed
        Sleep(static_cast<DWORD>(step * 1000));
        p.game.due = p.game.pacer.due(p.game.due_since = renderer::Presenter::now(), step);
    }
    const double now = renderer::Presenter::now();
    if (p.game.show_speed && now - p.game.told > 1) {
        if (p.game.told > 0) {
            const double percent = static_cast<double>(hardware.fields() - p.game.told_field) * p.field / (now - p.game.told) * 100;
            wchar_t text[96];
            if (p.game.pace == 100)
                swprintf_s(text, L"%ls - speed %.0f %% - %.1f ms of %.1f", Parts::title, percent, speed.recent(), p.field * 1000);
            else if (p.game.pace)
                swprintf_s(text, L"%ls - speed %.0f %% of %u %% - %.1f ms of %.1f", Parts::title, percent, p.game.pace, speed.recent(), p.field * 100000 / p.game.pace);
            else
                swprintf_s(text, L"%ls - speed %.0f %%, as fast as possible - %.1f ms", Parts::title, percent, speed.recent());
            p.window.set_title(text);
        }
        p.game.told = now;
        p.game.told_field = hardware.fields();
    }
    speed.field_starts();
    p.game.began = renderer::Presenter::now();
}

} // namespace ae3
