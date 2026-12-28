#include "screen.h"

#include "card_load.h"
#include "clock.h"
#include "drawing_thread.h"
#include "graphics.h"
#include "hardware.h"
#include "log.h"
#include "memory.h"
#include "speed.h"

#include "display.h"
#include "oddities.h" // common/
#include "tests/png.h"
#include "vector_programs.h"
#include "window/pacer.h"
#include "window/presenter.h"
#include "window/window.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <future>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

namespace ae3 {
namespace {

using Microsoft::WRL::ComPtr;

constexpr const wchar_t *title = L"Ape Escape 3";
constexpr std::uint32_t columns = 512; // of the game's picture
constexpr std::uint32_t lines(const Screen::Options &options) { return options.pal ? 512 : 448; }

constexpr double width_of(renderer::Form form) { return form == renderer::Form::wide ? 16.0 / 9 : 4.0 / 3; }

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
    if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &bytes)))
        fails("the picture cannot be read back from the graphics card");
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

// A picture that cannot be kept, for example on a full disk, is no reason to end a game.
void keep(ID3D11Device *device, ID3D11Texture2D *texture, const std::filesystem::path &file, bool smaller)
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

std::wstring wide(const std::string &utf8)
{
    std::wstring text(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), text.data(), static_cast<int>(text.size()));
    return text;
}

class WindowThread {
public:
    WindowThread(const renderer::Window::Options &options, bool full_screen)
    {
        std::promise<renderer::Window *> made;
        auto waiting = made.get_future();
        thread_ = std::thread([this, options, full_screen, &made] {
            std::optional<renderer::Window> window;
            try {
                window.emplace(options);
            } catch (...) {
                return made.set_exception(std::current_exception());
            }
            window->events.screens_changed = [this] { screens_changed = true; };
            window->events.key = [this](unsigned key, bool repeated) {
                if (key == VK_F9 && !repeated)
                    marks++;
            };
            made.set_value(&*window); // and `made` is gone
            run(*window, full_screen);
        });
        try {
            window_ = waiting.get();
        } catch (...) {
            thread_.join();
            throw;
        }
    }
    ~WindowThread()
    {
        ends_ = true;
        wake();
        thread_.join();
    }
    renderer::Window &window() { return *window_; }
    bool closed() const { return closed_; }
    void show() { shows_ = true, wake(); }
    void set_form(renderer::Form form) { form_ = form, wake(); }
    void set_title(std::wstring text)
    {
        {
            const std::lock_guard hold(lock_);
            title_ = std::move(text);
        }
        wake();
    }
    void set_notice(std::wstring text)
    {
        {
            const std::lock_guard hold(lock_);
            if (text == last_notice_)
                return;
            last_notice_ = text;
            notice_ = std::move(text);
        }
        wake();
    }
    std::atomic<bool> screens_changed{false};
    std::atomic<unsigned> marks{0}; // how often the player has pressed F9

private:
    void wake() { PostMessageW(window_->handle(), WM_NULL, 0, 0); }
    void run(renderer::Window &window, bool full_screen)
    {
        bool shown = false;
        renderer::Form form = renderer::Form::normal;
        while (!ends_) {
            if (!closed_ && !window.pump()) {
                closed_ = true;
                ShowWindow(window.handle(), SW_HIDE); // it stays until the swap chain is gone, but the player has seen the last of it
            }
            if (shows_ && !std::exchange(shown, true)) {
                if (full_screen)
                    window.set_full_screen(true);
                window.show();
                SetForegroundWindow(window.handle());
            }
            if (const renderer::Form wanted = form_; wanted != form)
                window.change_form(width_of(std::exchange(form, wanted)), width_of(wanted));
            std::optional<std::wstring> text, notice;
            {
                const std::lock_guard hold(lock_);
                text.swap(title_);
                notice.swap(notice_);
            }
            if (text)
                window.set_title(*text);
            if (notice)
                window.set_notice(*notice);
            closed_ ? Sleep(5) : window.wait(100);
        }
    }

    std::thread thread_;
    renderer::Window *window_ = nullptr;
    std::atomic<bool> closed_{false}, ends_{false}, shows_{false};
    std::atomic<renderer::Form> form_{renderer::Form::normal};
    std::mutex lock_;
    std::optional<std::wstring> title_, notice_;
    std::wstring last_notice_;
};

} // namespace

// What belongs to the drawing thread: everything down to `scale`. The game's thread only waits for the screen with the presenter, in a copy of the pointer.
struct Screen::Parts { // they go in the opposite order
    explicit Parts(const Options &o)
        : options(o), window({title, o.width, o.height, o.hidden}, o.full_screen), field(PictureClock::seconds_of_a_field()), pacer(field), refresh(field) {}
    ~Parts()
    {
        try {
            drawing.run([this] { drawing.around = {}, drawing.rests = {}, load.forget(), backend.reset(), presenter.reset(); }); // on the thread that has used them
        } catch (const std::exception &) {
        }
    }
    Options options;
    WindowThread window;
    renderer::Memory memory;
    renderer::PaletteMemory palettes{}; // from one backend to the next, and so is this:
    std::vector<std::uint8_t> download; // a picture that a list has asked for and not fetched yet
    std::shared_ptr<renderer::Presenter> presenter;
    std::unique_ptr<renderer::Direct3D11> backend;
    CardLoad load;
    Fineness fineness{PictureClock::seconds_of_a_field()}; // for a scale that nobody has set
    double card_time = 0, card_longest = 0; // seconds that the card has worked
    double card_now = 1;                    // for one of the last fields; long, as long as it has not said anything
    std::uint64_t card_fields = 0;          // for so many fields
    std::string card;
    bool shown = false;
    unsigned scale = 0, wanted = 0; // wanted: what the window needs
    unsigned most_scale = renderer::Direct3D11::highest_scale; // less when the card has had no room for more
    std::uint64_t card_number = 0; // renderer::card_of(): 0 if the processor draws
    bool had_card = false;         // at the start: one that can be used here
    bool looks_for_better = false; // after a loss, until the best card draws again
    unsigned returns = 0;          // to a better one
    double looked = 0, trouble = 0; // when: for a better card, and when Direct3D has refused something
    unsigned troubles = 0;          // in the last seconds
    renderer::Form drawn_form = renderer::Form::normal; // of the picture that is drawn

    std::mutex lock; // for `presenter`
    std::shared_ptr<renderer::Presenter> presenter_now()
    {
        const std::lock_guard hold(lock);
        return presenter;
    }
    std::atomic<bool> new_device{false}, looks_for_card{false}, waits_for_player{false}, loses{false}; // loses: for a test
    std::atomic<std::uint64_t> read_backs{0}; // how often the processor has waited for the card

    const double field; // seconds
    renderer::Pacer pacer;
    renderer::Reserve reserve;
    std::atomic<double> refresh; // seconds
    unsigned due = 1; // fields that the game may still run before it has to ask for a refresh
    double due_since = 0; // the refresh for which they are due
    double began = 0; // when the game has begun with this field
    double told = 0;
    std::uint64_t told_field = 0;
    unsigned marks = 0;
    renderer::Form form = renderer::Form::normal; // as the game is set
    Graphics::Ticket field_end = 0; // the last list or picture that the field before has posted
    struct Asked { // a picture: its place among the lists, and its number for the drawing thread, which is known when the lists before it are done
        Graphics::Ticket ticket = 0;
        std::size_t work = 0;
    };
    std::array<Asked, 4> asked; // the last ones
    std::uint64_t asked_count = 0;
    std::atomic<std::uint64_t> done_count{0}; // so many of them are on their way to the screen, or left out
    DrawingThread drawing; // the first to go
};

Screen::Screen(const Options &options) : parts_(std::make_unique<Parts>(options))
{
    if (!options.pictures.empty())
        std::filesystem::create_directories(options.pictures);
    parts_->drawing.run([this] {
        make_device(false);
        parts_->drawing.around = [&p = *parts_](bool begins) {
            if (p.backend)
                begins ? p.load.work_begins(p.presenter->device()) : p.load.work_ends();
        };
        parts_->drawing.rests = [&p = *parts_] { p.load.no_more_work(); };
    });
    graphics.use(parts_->drawing, [jacket = options.kei_jacket](std::span<std::uint8_t> data, renderer::Packets &packets) {
        return std::make_unique<renderer::VectorPrograms>(std::span<const std::uint8_t>(), data, packets, jacket);
    }, false); // with a thread: field() calls reach()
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
    said([this] { parts_->drawing.run([] {}); }); // and the last picture is on its way, with the times that are told below
    if (const Parts &p = *parts_; p.card_fields)
        tell("The graphics card has worked %.2f ms for a field, the longest %.1f, at the end with %u times the game's resolution", p.card_time / static_cast<double>(p.card_fields) * 1000,
             p.card_longest * 1000, p.scale);
}

bool Screen::closed() const { return parts_->window.closed(); }
void Screen::on_drawing_thread(std::function<void()> work)
{
    graphics.wait();
    parts_->drawing.run(std::move(work));
}
bool Screen::looks_for_card() const { return parts_->looks_for_card; }
bool Screen::waits_for_player() const { return parts_->waits_for_player; }
void Screen::say(const std::string &text) { parts_->window.set_notice(wide(text)); }

// Also after a loss of the device. While a driver is replaced there is no card for some seconds.
void Screen::make_device(bool again)
{
    Parts &p = *parts_;
    if (p.backend)
        p.palettes = p.backend->palettes(), p.download = p.backend->finish_download();
    const auto drop = [&p] {
        p.drawing.to = nullptr;
        p.load.forget();
        p.backend.reset();
        const std::lock_guard hold(p.lock);
        p.presenter.reset();
    };
    drop();
    for (int attempt = 0;; attempt++) {
        try {
            const auto device = renderer::make_best_device(again && attempt < 20, p.options.card);
            auto made = std::make_shared<renderer::Presenter>(p.window.window(), device);
            {
                const std::lock_guard hold(p.lock);
                p.presenter = std::move(made);
            }
            p.card = renderer::name_of(device.Get());
            p.card_number = renderer::card_of(device.Get());
            p.had_card |= p.card_number != 0;
            p.looks_for_better = again && p.had_card;
            p.fineness.new_card(again || !p.card_number || renderer::is_integrated(device.Get())); // a card that was lost may have had too much to do
            p.card_now = 1;
            p.looked = renderer::Presenter::now();
            p.scale = 0;
            fit_scale();
            p.new_device = true;
            tell("The graphics card: %s, %u times the game's resolution", p.card.c_str(), p.scale);
            const auto there = renderer::names_of_cards();
            for (const std::string &name : there)
                if (there.size() > 1 || name != p.card)
                    tell("  There is: %s", name.c_str());
            if (!there.empty() && p.options.card != renderer::processor && !renderer::is_card(there[renderer::choose_card(there, p.options.card)], p.options.card))
                tell("No card has \"%s\" in its name, so the fastest one draws", p.options.card.c_str());
            return;
        } catch (const std::exception &) {
            drop();
            if (!again || attempt == 24)
                throw;
            Sleep(500);
        }
    }
}

// At least one point for each pixel of the window. Finer than that would only cost time.
void Screen::fit_scale()
{
    Parts &p = *parts_;
    unsigned wanted = p.options.scale;
    if (!wanted) {
        const auto shown = renderer::television(p.window.window().width(), p.window.window().height(), p.drawn_form);
        const std::uint32_t down = lines(p.options);
        wanted = std::clamp(std::max((shown.height + down - 1) / down, (shown.width + columns - 1) / columns), 1u, renderer::Direct3D11::highest_scale);
        p.wanted = wanted;
        wanted = std::min(wanted, p.fineness.most());
    }
    if (p.looks_for_better && !p.card_number) // the processor draws for a moment, and that is slow enough
        wanted = 1;
    wanted = std::min(wanted, p.most_scale);
    if (wanted == p.scale)
        return;
    const bool resizing = p.backend != nullptr;
    if (resizing) {
        p.backend->write_back();
        p.palettes = p.backend->palettes();
        p.download = p.backend->finish_download();
        p.drawing.to = nullptr; // if the next line fails, there is none
        p.backend.reset();
        p.scale = 0;
    }
    p.backend = std::make_unique<renderer::Direct3D11>(p.presenter->device(), p.memory, wanted, false);
    p.backend->set_palettes(p.palettes);
    if (!p.download.empty())
        p.backend->set_download(std::exchange(p.download, {}));
    p.drawing.to = p.backend.get();
    p.scale = wanted;
    if (resizing)
        tell("The picture is drawn with %u times the game's resolution now", wanted);
}

// On the drawing thread. The registers say which part of the memory is shown: PMODE, SMODE1, SMODE2, SRFSH, SYNCH1, SYNCH2, SYNCV, DISPFB1, DISPLAY1,
// DISPFB2, DISPLAY2. All of it by value: the game's thread is in the next field already. `late`: when this one began, the next was due as well.
void Screen::draw(bool shows, bool late, const std::array<std::uint64_t, 15> &r, bool second_field, renderer::Form form, const std::filesystem::path &file)
{
    Parts &p = *parts_;
    if (!p.backend) // no device could be made, and the game's thread is about to hear of it
        return;
    p.drawn_form = form;
    const bool saves = !file.empty(), minimized = p.window.window().minimized();
    const auto begin_again = [&] {
        p.looks_for_card = true;
        make_device(true);
        p.looks_for_card = false;
    };
    try {
        // While a driver was replaced, another card or the processor may have taken over. The game goes back to the best one as soon as that is there.
        if (constexpr double between = 5; p.looks_for_better && renderer::Presenter::now() - p.looked > between) {
            p.looked = renderer::Presenter::now();
            const std::uint64_t best = renderer::best_card(p.options.card);
            if (best && best != p.card_number && p.returns++ < 10)
                throw renderer::DeviceLost("a better one is there again");
            p.looks_for_better = !best;
        }
        if (p.loses.exchange(false))
            throw renderer::DeviceLost("as the test wants it");
        const auto done = p.backend->take_counts();
        p.read_backs += done.read_backs;
        const auto end_of_field = [&] { // the card gets no further behind, also where nothing is shown
            const auto earlier = p.load.field_ends(p.presenter->device(), {.scale = p.scale, .draws = done.draws, .late = late, .seen = !minimized});
            if (earlier.seconds >= 0) {
                p.card_time += earlier.seconds, p.card_fields++, p.card_now = earlier.seconds;
                p.card_longest = std::max(p.card_longest, earlier.seconds);
            }
            if (p.options.scale)
                return;
            p.fineness.done(earlier);
            p.fineness.ends(done.draws, p.wanted, !minimized);
            if (p.fineness.most() > p.scale && !minimized) // now, while there is nothing to draw: the next field can be the first of a stage
                fit_scale();
        };
        if (!shows || (minimized && !saves)) {
            p.backend->not_shown();
            return end_of_field();
        }
        p.load.work_ends(); // from here on the card may have to wait for the screen, and that says nothing about how fast it is
        fit_scale();
        const auto surface = p.presenter->begin(form);
        p.reserve.waited(p.presenter->waited(), p.card_now, p.refresh);
        if (r[0] & 3) { // a circuit is switched on: before the game's first picture there is nothing to show
            auto display = renderer::decode_display({r[0], r[2], r[7], r[8], r[9], r[10], p.options.pal});
            display.second_field = second_field;
            p.backend->show(display, surface.view, surface.picture);
        }
        if (saves)
            keep(p.presenter->device(), surface.texture, file, file.parent_path() == p.options.marks);
        p.presenter->present(p.options.hidden);
        if (!p.options.hidden && !std::exchange(p.shown, true))
            p.window.show();
        end_of_field();
    } catch (const renderer::DeviceLost &problem) {
        tell("The graphics card is gone (%s). It is looked for again", problem.what());
        begin_again();
    } catch (const std::exception &problem) {
        // Direct3D refuses something, although the card is there. A device made anew forgets what was wrong with the old one, and where there is no room a smaller
        // picture needs less. If neither helps for a quarter of a minute, the game ends with what Direct3D has said.
        constexpr unsigned tries = 30, at_once = 8;
        const double now = renderer::Presenter::now();
        if (now - std::exchange(p.trouble, now) > 10)
            p.troubles = 0;
        if (oddities.strict() || ++p.troubles > tries)
            throw;
        if (dynamic_cast<const renderer::NoRoom *>(&problem) && p.scale > 1)
            p.most_scale = p.scale - 1;
        tell("The picture could not be drawn: %s. Once more from the beginning", problem.what());
        if (p.troubles > at_once) {
            p.looks_for_card = true; // no time that counts
            Sleep(500);
        }
        begin_again();
    }
}

// Behind all that the lists so far draw
void Screen::show_later(std::function<void()> work)
{
    Parts &p = *parts_;
    Parts::Asked &place = p.asked[p.asked_count++ % p.asked.size()];
    place.ticket = graphics.post([&p, &place, work = std::move(work)] {
        place.work = p.drawing.later([&p, work] {
            work();
            p.done_count++;
        });
    });
}

// Until at most so many pictures are not on their way
void Screen::wait_for_all_but(std::size_t pictures)
{
    Parts &p = *parts_;
    if (p.asked_count <= pictures)
        return;
    const Parts::Asked &place = p.asked[(p.asked_count - pictures - 1) % p.asked.size()];
    graphics.reach(place.ticket);
    p.drawing.wait_for(place.work);
}

void Screen::set_title(const wchar_t *more) { parts_->window.set_title(std::wstring(title) + L" - " + more); }

void Screen::wait_for_player()
{
    Parts &p = *parts_;
    set_title(L"press a button to go on");
    p.waits_for_player = true;
    bool let_go = false; // a button that is held already does not count
    while (!let_go || !p.options.pressed()) {
        let_go = let_go || !p.options.pressed();
        if (p.window.closed())
            throw std::runtime_error("the window has been closed");
        Sleep(5);
    }
    p.waits_for_player = false;
    p.window.set_title(title);
    p.pacer.restart();
}

void Screen::field()
{
    Parts &p = *parts_;
    speed.field_ends();
    speed.other_threads(graphics.drawing_time(), p.drawing.time(), p.read_backs);
    const std::uint64_t field = hardware.fields();
    // The lists of the field before have to be done now. In every field, also where none is shown, because here the game hears of messages from
    // vector programs: that must not depend on how fast this PC is.
    graphics.reach(p.field_end);
    hardware.take_messages();
    p.field_end = graphics.posted();
    std::filesystem::path file; // for the picture, if this one is kept
    if (!p.options.pictures.empty() && field % p.options.every == 0 && field >= p.options.from) {
        file = p.options.pictures / ("field-" + std::to_string(1'000'000 + field).substr(1) + ".png");
        tell("Picture %s", file.filename().string().c_str());
    }
    if (const unsigned marks = p.window.marks; marks != p.marks) {
        p.marks = marks;
        tell("The player has marked this moment: number %u, field %llu", marks, static_cast<unsigned long long>(field));
        if (!p.options.marks.empty() && file.empty())
            file = p.options.marks / ("mark-" + std::to_string(marks) + "-field-" + std::to_string(field) + ".png");
    }
    const bool saves = !file.empty();
    // 1 stands for "Widescreen". Then the game shows more at the sides, in as many columns, and counts on a television that makes the picture 16:9.
    const bool is_wide = p.options.screen_size && *at<const std::uint32_t>(p.options.screen_size) == 1;
    const auto form = is_wide ? renderer::Form::wide : renderer::Form::normal;
    if (form != std::exchange(p.form, form)) {
        p.window.set_form(form);
        tell("The picture is %s now, as the game is set", form == renderer::Form::wide ? "16:9" : "4:3");
    }
    if (p.window.closed())
        throw std::runtime_error("the window has been closed");
    if (p.options.lose_card_at && field == p.options.lose_card_at)
        p.loses = true;
    bool late = false;
    const auto end = [&](bool shows) {
        show_later([this, shows, late, registers = hardware.picture_registers(), second = (field & 1) != 0, form, file] { draw(shows, late, registers, second, form, file); });
    };
    if (p.options.hidden) {
        end(saves);
        wait_for_all_but(2);
        speed.shown();
        return speed.field_starts();
    }
    if (p.options.way_to_player) {
        const double way = p.options.way_to_player();
        if (way < 1) {
            end(field % 8 == 0 || saves); // a picture now and then
            wait_for_all_but(1);
            if (field % 64 == 0) {
                wchar_t text[64];
                swprintf_s(text, L"going on from last time: %.0f %%", way * 100);
                set_title(text);
            }
            speed.shown();
            return speed.field_starts();
        }
        p.options.way_to_player = {};
        end(true);
        wait_for_all_but(0);
        wait_for_player();
    }
    // A pointer to the presenter is kept only for a moment: while there is one, a new device gets no swap chain for the window.
    double refresh = p.field;
    if (const auto presenter = p.presenter_now()) {
        if (p.window.screens_changed.exchange(false))
            presenter->screens_changed();
        p.refresh = refresh = presenter->refresh();
    }
    if (p.new_device.exchange(false))
        p.pacer.restart();
    if (p.due)
        p.due--;
    late = p.due && refresh < 1.02 * p.field; // on a slower screen that says nothing: the game always runs some fields there that it cannot show
    const double done = renderer::Presenter::now();
    const bool wanted = p.pacer.shows(p.due, refresh, p.done_count != p.asked_count, done - p.due_since, done - p.began);
    const bool shows = saves || (wanted && !p.reserve.takes_one());
    end(shows);
    wait_for_all_but(1); // the picture before has to be on its way: never more than one behind
    speed.shown(shows, late);
    while (!p.due) {
        if (p.window.closed())
            throw std::runtime_error("the window has been closed");
        try {
            if (const auto presenter = p.presenter_now()) {
                p.due = p.pacer.due(p.due_since = presenter->wait_for_refresh(false), refresh);
                continue;
            }
        } catch (const renderer::DeviceLost &) { // the drawing thread notices as well, at its next picture
        }
        constexpr double step = 0.005; // a new device is being made. Until then a clock keeps the game at its speed
        Sleep(static_cast<DWORD>(step * 1000));
        p.due = p.pacer.due(p.due_since = renderer::Presenter::now(), step);
    }
    const double now = renderer::Presenter::now();
    if (p.options.show_speed && now - p.told > 1) {
        if (p.told > 0) {
            const double percent = static_cast<double>(hardware.fields() - p.told_field) * p.field / (now - p.told) * 100;
            wchar_t text[96];
            swprintf_s(text, L"%ls - speed %.0f %% - %.1f ms of %.1f", title, percent, speed.recent(), p.field * 1000);
            p.window.set_title(text);
        }
        p.told = now;
        p.told_field = hardware.fields();
    }
    speed.field_starts();
    p.began = renderer::Presenter::now();
}

} // namespace ae3
