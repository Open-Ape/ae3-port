// The program's window with its drawing thread, without a game: hidden, and with the processor as the card. One part at a time, named by the first argument.
#include "check.h"
#include "clock.h"
#include "hardware.h"
#include "jumps.h"
#include "log.h"
#include "memory.h"
#include "replacements.h"
#include "program/screen.cpp" // the inside of both is of interest here
#include "program/card_load.cpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <random>
#include <string_view>
#include <utility>

// The screen test target links distance.cpp separately.
namespace ae3::scenery {
std::pair<Address, bool> level(Address first, unsigned count, float distance);
Address pose(Address animator, unsigned level, unsigned node);
}

namespace {

using namespace ae3;

Screen::Options hidden(unsigned scale)
{
    Screen::Options options;
    options.hidden = true, options.scale = scale, options.card = "processor";
    return options;
}

// The end of a field, as the game's thread asks for it
void field_ends(Screen &screen)
{
    std::array<std::uint64_t, 15> registers{};
    registers[0] = 1; // a picture of 512 x 448
    registers[7] = 8u << 9;
    registers[8] = 652 | (50u << 12) | (511ull << 32) | (447ull << 44);
    screen.draw(true, false, registers, false, renderer::Form::normal, {});
    screen.parts_->card.load.work_begins(screen.parts_->card.presenter->device());
}

// A game that draws. On the drawing thread
void sprite(Screen::Parts &p)
{
    renderer::State state{};
    state.frame = {0, 8, renderer::Format::C32, 0};
    state.depth = {128, renderer::Format::Z24, renderer::DepthTest::always, false};
    state.scissor = {0, 0, 511, 447};
    const renderer::Vertex corners[]{{0, 0}, {32 * 16, 16 * 16, 0, 128, 128, 128, 128}};
    const std::uint32_t both[]{0, 1};
    p.card.backend->draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
}

// The present field takes longer because of this, as the card's clock sees it. Where other programs use the processor as well, the card is behind. So it first has
// to do all that it has got, otherwise this piece of work begins for it in the middle of the pause. On the drawing thread
void pause(Screen::Parts &p, double seconds)
{
    ID3D11Device *const device = p.card.presenter->device();
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    const D3D11_QUERY_DESC form{D3D11_QUERY_EVENT, 0};
    ComPtr<ID3D11Query> done;
    CHECK(SUCCEEDED(device->CreateQuery(&form, &done)));
    context->End(done.Get());
    while (context->GetData(done.Get(), nullptr, 0, 0) == S_FALSE)
        Sleep(1);
    Sleep(static_cast<DWORD>(seconds * 1000));
}

// An integrated card that has had a lot of time to spare for 20 seconds. The picture may be finer as soon as the game draws nothing for five fields. On the drawing thread
void has_time(Screen &screen)
{
    Screen::Parts &p = *screen.parts_;
    for (std::size_t i = 0; i <= CardLoad::most_on_their_way; ++i)
        field_ends(screen);
    p.card.fineness.new_card(true);
    CHECK(p.card.scale == 1 && p.card.wanted > 1);
    for (int i = 0; i < 30 + 20 * 60; ++i)
        p.card.fineness.ends(200, p.card.wanted), p.card.fineness.done({0.0005, 1, 200});
}

// The renderer is made anew for a finer picture. That has to happen while the game draws nothing, not in the first field of the stage that comes then.
void finer()
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        has_time(screen);
        for (int i = 0; i < 5; ++i)
            field_ends(screen);
        const unsigned before = p.card.scale;
        sprite(p);
        const auto *const renderer = p.card.backend.get();
        field_ends(screen);
        std::printf("finer: %ux, after five empty fields %ux, after the first picture of a stage %ux\n", 1u, before, p.card.scale);
        CHECK(before == p.card.wanted && p.card.scale == before && p.card.backend.get() == renderer);
    });
}

// The last pictures of a stage were hard to draw. The card says so when the game draws nothing any more, and that still counts.
void hard_end()
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        has_time(screen);
        double took = 0;
        for (int i = 0; i < 3; ++i) {
            for (int draws = 0; draws < 100; ++draws)
                sprite(p);
            pause(p, 0.005);
            field_ends(screen);
        }
        for (int i = 0; i < 10; ++i) {
            field_ends(screen);
            if (i < 3)
                took += p.card.card_now / 3;
        }
        std::printf("hard end: %.2f ms for each of the last pictures, and %ux afterwards\n", took * 1000, p.card.scale);
        CHECK(took > 0.00225 && p.card.scale == 1); // twice as fine it would be more than 9 ms
    });
}

// The player brings the window back while the game draws again: these pictures count, although the card still speaks of the time without a window
void brought_back()
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        has_time(screen);
        for (int i = 0; i < 4; ++i)
            field_ends(screen);
        p.window.window().minimized_ = true;
        for (int i = 0; i < 8; ++i)
            field_ends(screen);
        CHECK(p.card.scale == 1); // nobody sees it
        p.window.window().minimized_ = false;
        for (int i = 0; i < 3; ++i)
            sprite(p), field_ends(screen);
        for (int i = 0; i < 4; ++i)
            field_ends(screen);
        CHECK(p.card.scale == 1);
        field_ends(screen);
        std::printf("brought back: %ux after five empty fields\n", p.card.scale);
        CHECK(p.card.scale == p.card.wanted);
    });
}

// A list asks for a picture and fetches it in the next field, and in between there is another renderer
void fetched_later()
{
    Screen screen(hidden(0));
    Screen::Parts &p = *screen.parts_;
    screen.on_drawing_thread([&] { has_time(screen); });
    std::vector<std::uint8_t> data(8 * 8 * 4);
    for (std::size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<std::uint8_t>(i);
    const std::vector<std::uint8_t> other(data.size(), 0x33);
    const renderer::Area area{0, 8, renderer::Format::C32, 0, 0, 8, 8};
    struct Case {
        const char *between;
        bool scale, device;
    };
    for (const auto &[between, scale, device] : {Case{"nothing", false, false}, Case{"another scale", true, false}, Case{"a new device", false, true}, Case{"both", true, true}}) {
        p.drawing.upload({area, 0, 64, data});
        p.drawing.start_download(area);
        p.drawing.upload({area, 0, 64, other}); // is not meant
        p.drawing.run([&] {
            if (scale)
                p.card.requested = p.card.scale == 2 ? 3 : 2, p.card.fit_scale();
            if (device)
                p.card.make_device(true);
        });
        const auto fetched = p.drawing.finish_download();
        std::printf("fetched later: %s in between, now %ux, %zu of %zu bytes\n", between, p.card.scale, fetched.size(), data.size());
        CHECK(fetched == data && p.drawing.finish_download().empty());
        p.drawing.upload({area, 0, 64, other}); // once more: with a device that is lost everything goes that the card had
        p.drawing.start_download(area);
        CHECK(p.drawing.finish_download() == other);
    }
}

// A European game has 512 lines, and its usual place on the television is another one. The last lines of its picture are the last ones of its place in the window.
// On a small screen the window is flatter than the picture, and then there is black at both sides.
void european(unsigned width, unsigned height)
{
    PictureClock::set(PictureClock::Standard::pal);
    auto options = hidden(1);
    options.pal = true, options.width = width, options.height = height;
    Screen screen(options);
    CHECK(screen.parts_->field == 0.02);
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        renderer::State state{};
        state.frame = {0, 8, renderer::Format::C32, 0};
        state.depth = {128, renderer::Format::Z24, renderer::DepthTest::always, false};
        state.scissor = {0, 0, 511, 511};
        const renderer::Vertex corners[]{{0, 496 * 16}, {512 * 16, 512 * 16, 0, 200, 200, 200, 128}}; // sixteen lines at the lower edge
        const std::uint32_t both[]{0, 1};
        p.card.backend->draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
        std::array<std::uint64_t, 15> registers{};
        registers[0] = 1;
        registers[7] = 8u << 9;
        registers[8] = 684 | (66u << 12) | (4u << 23) | (2559ull << 32) | (511ull << 44); // as the game sets it
        screen.draw(true, false, registers, false, renderer::Form::normal, {});
        const auto surface = p.card.presenter->begin(renderer::Form::normal);
        const auto display = renderer::decode_display({registers[0], 0, registers[7], registers[8], 0, 0, true});
        CHECK(display.picture.width == 512 && display.picture.height == 512 && display.right == 0 && display.down == 0);
        p.card.backend->show(display, surface.view, surface.picture);
        const auto image = read_back(p.card.presenter->device(), surface.texture);
        const auto is_lit = [&](std::uint32_t x, std::uint32_t y) { return image.rgba[(std::size_t{y} * image.width + x) * 4] > 100; };
        const auto &place = surface.picture;
        const std::uint32_t end = place.y + place.height, band = place.y + place.height * 496 / 512;
        std::printf("european: %u x %u at %u, %u in a window of %u x %u, the last sixteen of 512 lines begin at %u\n", place.width, place.height, place.x, place.y, image.width, image.height, band);
        for (const std::uint32_t x : {place.x + 2, place.x + place.width / 2, place.x + place.width - 3})
            CHECK(is_lit(x, end - 2) && is_lit(x, band + 4) && !is_lit(x, band - 4) && !is_lit(x, place.y + 2));
        CHECK(place.x < 3 || (!is_lit(place.x - 3, end - 2) && !is_lit(image.width - place.x + 2, end - 2)));
        p.card.presenter->present(true);
    });
    PictureClock::set(PictureClock::Standard::ntsc);
}

// The card answers some fields later. What it says about a window that was minimized then does not count for the picture that is seen now.
void restored(double seconds)
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        p.card.fineness.new_card(false);
        for (std::size_t i = 0; i <= CardLoad::most_on_their_way; ++i)
            field_ends(screen);
        p.card.fineness.new_card(false);
        const unsigned before = p.card.scale;
        CHECK(before > 1);
        // Two seconds with a little too much work, and most of a third one, which ends with the answers that come after that. With one very bad field it is too much as well
        for (std::size_t i = 0; i < 30 + 3 * 60 - 2 * CardLoad::most_on_their_way; ++i)
            p.card.fineness.done({0.0132, before, 200});
        p.window.window().minimized_ = true;
        for (std::size_t i = 0; i < CardLoad::most_on_their_way; ++i) {
            if (i + 1 == CardLoad::most_on_their_way && seconds > 0)
                pause(p, seconds);
            field_ends(screen);
        }
        CHECK(p.card.fineness.most() >= before);
        p.window.window().minimized_ = false;
        double longest = 0;
        for (std::size_t i = 0; i < 2 * CardLoad::most_on_their_way; ++i)
            field_ends(screen), longest = std::max(longest, p.card.card_now);
        std::printf("restored: the card says up to %.1f ms about the time without a picture, %ux before and %ux afterwards\n", longest * 1000, before, p.card.scale);
        CHECK(p.card.scale == before && (seconds == 0 || longest > seconds / 2));
    });
}

// The times that are told at the end are those of all pictures, also of the last one, and also if the last list behind it fails.
void end(const char *file, bool fails)
{
    open_log(file);
    // A long wait followed by a fast marked picture. Never put timings in a deterministic log.
    {
        using Step = renderer::DrawingStep;
        using Cost = renderer::DrawingCost;
        Step::finish();
        Step::textures({7, 12345, 42, 35, true});
        Step::queue(.125, true, false);
        Step::queue(.004, true, true);
        Step::occluded();
        auto slow = Step::finish();
        slow.times[Cost::wait] = std::chrono::milliseconds(129);
        const auto next = Step::finish();
        CHECK(!next.store.available && !next.timeouts && !next.extra_misses && !next.occluded && next.queue_ms == 0);
        Speed probe;
        probe.drawing(900, slow, true, 77);
        probe.into_log(true);
        probe.drawing(901, slow, true, 0);
        probe.drawing(902, next, true, 99);
        probe.waiting_for("previous picture");
        probe.stopped();
    }
    speed.into_log(true);
    {
        auto options = hidden(1);
        options.pictures = "screen_tests", options.every = 1000;
        const Screen screen(options);
        screen.parts_->window.marks = 17;
        hardware.run_to(PictureClock::field_start(CardLoad::most_on_their_way));
        graphics.wait(); // only one thread at a time may give work to the drawing thread, and until now that is the one with the lists
        screen.parts_->drawing.later([] { Sleep(100); });
        hardware.run_to(PictureClock::field_start(CardLoad::most_on_their_way + 1)); // the first answer comes with the last field
        if (fails)
            graphics.post([] { throw std::runtime_error("the last list fails"); });
    }
    speed.into_log(false);
    close_log();
    std::ifstream log(file);
    bool told = false, failed = false, delay = false, recovered = false, stopped = false;
    unsigned marks = 0;
    for (std::string line; std::getline(log, line);) {
        const auto has = [&](std::string_view word) { return line.find(word) != std::string::npos; };
        told |= has("The graphics card has worked");
        failed |= has("the last list fails");
        CHECK(!has("mark 77") && !has("picture 900,"));
        if (has("F9 mark 17 completed")) ++marks;
        delay |= has("Delayed picture 901, longest draw step frame wait 129.00") &&
                 has("texture store 7 entries, 12345 bytes, 42 made, 35 dropped") &&
                 has("queue wait 129.00 ms, 1 timeouts, 1 extra misses, 1 occluded presents");
        recovered |= has("Marked picture 902,") && has("queue wait 0.00 ms");
        stopped |= has("Watchdog at previous picture, drawing thread in between timed steps");
    }
    CHECK(marks == 1 && delay && recovered && stopped);
    std::printf("end: the time of the card is %s%s\n", told ? "told" : "missing", failed ? ", and what has failed" : "");
    CHECK(told && failed == fails);
}

// The pictures between two steps of the game, as far as the drawing thread makes them: with numbers instead of a card. What the game draws arrives once and in its
// order, whatever comes behind it. The passes get the same from the first marked list on, but such a list draws itself there, and the copy to the display comes once
// more at the end.
struct Numbers final : renderer::Backend {
    std::vector<unsigned> &to;
    explicit Numbers(std::vector<unsigned> &numbers) : to(numbers) {}
    void draw(const renderer::Draw &d) override { to.push_back(d.vertices[0].x); }
    void upload(const renderer::Upload &) override {}
    void copy(const renderer::Copy &) override {}
    std::vector<std::uint8_t> download(const renderer::Area &) override { return {}; }
    void load_palette(const renderer::PaletteLoad &) override {}
    void flush_textures() override {}
    static void send(renderer::Backend &backend, unsigned number, bool shows = false)
    {
        renderer::State state{};
        if (shows) // as the game copies its picture to where it is shown
            state.frame = {8, 8, renderer::Format::C32, 0xff000000}, state.texture.on = true, state.texture.width64 = 8;
        const renderer::Vertex corners[2]{{static_cast<std::uint16_t>(number), 0}, {}};
        constexpr std::uint32_t both[]{0, 1};
        backend.draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
    }
};

// The game's last draw and the first extra one must use the same mesh.
// Use the actual 128-byte records, including a separate mesh for each level.
void scenery_levels()
{
    constexpr Address first = ram.end - 4096, second = first + 128, third = second + 128;
    const auto range = [](Address entry, float start, float finish) {
        *at<Address>(entry + 4) = entry + 512;
        *at<Address>(entry + 512) = 0x5f443349;
        *at<float>(entry + 48) = start;
        *at<float>(entry + 52) = finish;
    };
    range(first, 0, 200);
    range(second, 200, 800);
    range(third, 800, 1000);
    const auto check = [](unsigned count, float distance, Address expected, bool extra) {
        const auto [entry, added] = scenery::level(first, count, distance);
        CHECK(entry == expected && added == extra);
    };
    const auto past = [](float d) { return std::nextafter(d, 20000.f); };
    check(0, 500, 0, false);
    check(4, 500, 0, false);
    check(1, 0, 0, false); // the camera returns zero when the sphere is out of view
    check(1, 200, first, false);
    check(1, past(200), first, true);
    check(2, 200, first, false);
    check(2, past(200), second, false);
    check(2, 800, second, false);
    check(2, past(800), second, true);
    check(3, 800, second, false);
    check(3, past(800), third, false);
    check(3, 1000, third, false);
    check(3, past(1000), third, true);
    check(3, 5000, third, true); // no second cutoff at four times the range
    range(third, 600, 800);
    check(3, 700, second, false); // overlap
    check(3, 800, second, false);
    check(3, past(800), second, true); // tied ends, the third mesh was never drawn
    range(second, 300, 800);
    check(2, past(200), 0, false);
    check(2, 300, second, false);
    range(first, 50, 100);
    check(1, 49, 0, false);
    check(1, past(100), first, true);
    range(first, 0, 99);
    check(1, 100, 0, false);
    range(first, 0, 10000);
    check(1, past(10000), 0, false);
    range(first, 0, 900);
    check(2, 901, 0, false); // descending ends
    range(first, 0, 200);
    *at<Address>(second + 4) = 0;
    check(2, 801, 0, false); // no return to the finest mesh on a missing last mesh

    constexpr Address animator = first + 1024, matrices = first + 1536, lods = first + 2048;
    *at<Address>(animator + 0x70) = matrices;
    *at<Address>(animator + 0x6c) = *at<Address>(animator + 0xc4) = 3;
    *at<Address>(animator + 0x130) = lods;
    for (const auto handle : {lods, lods + 16}) {
        *at<Address>(handle) = *at<Address>(handle + 8) = 2;
        *at<Address>(handle + 4) = handle + 32;
        *at<std::uint16_t>(handle + 34) = 0xffff;
    }
    *at<std::uint16_t>(lods + 32) = 2;
    *at<std::uint16_t>(lods + 48) = 1;
    // Neither mapping is an identity. No guest scratch matrix may be filled.
    protect({first, ram.end}, Access::read);
    check(1, past(200), first, true);
    CHECK(scenery::pose(animator, 0, 0) == matrices);
    CHECK(scenery::pose(animator, 1, 0) == matrices + 128);
    CHECK(scenery::pose(animator, 2, 0) == matrices + 64);
    CHECK(!scenery::pose(animator, 1, 1)); // unmapped
    CHECK(!scenery::pose(animator, 1, 2)); // outside this level
    CHECK(!scenery::pose(animator, 0, 3)); // outside the finest level
    CHECK(!scenery::pose(animator, 3, 0)); // only two coarser levels
    protect({first, ram.end}, Access::read_write);
    *at<Address>(lods + 8) = 0;
    CHECK(!scenery::pose(animator, 1, 0));
    *at<Address>(lods + 8) = 2;
    *at<std::uint16_t>(lods + 32) = 3;
    CHECK(!scenery::pose(animator, 1, 0));
    *at<Address>(animator + 0x130) = 0;
    CHECK(!scenery::pose(animator, 2, 0));
    std::memset(at(first), 0, ram.end - first);
}

void monitor_changes()
{
    GameMap map;
    Jumps jumps(map);
    Screen screen(hidden(0)); // automatic detail
    auto &p = *screen.parts_;
    p.extra.between = std::make_unique<Between>(jumps, p.drawing, true);
    renderer::ListData unobserved;
    Between::include_figure(unobserved);
    CHECK(!unobserved.notes);
    p.both.refresh = p.game.presenter_now()->refresh();
    p.game.presenter_now()->screens_changed();
    screen.on_drawing_thread([&] { field_ends(screen); });
    CHECK(p.game.presenter_now()->refresh() > 0);
}

void between()
{
    std::minstd_rand chance(1);
    const auto up_to = [&chance](unsigned most) { return static_cast<unsigned>(chance() % (most + 1)); };
    constexpr unsigned names = 60000; // of marked lists; what is drawn has smaller numbers
    std::vector<unsigned> card;
    Numbers real(card);
    DrawingThread thread;
    thread.run([&] { thread.to = &real; });
    bool kept = false;       // the field before has asked for what was there before the first marked list
    std::size_t kept_at = 0; // so much of the field had arrived then
    unsigned with = 0, without = 0;
    for (unsigned field = 0; field < 400; ++field) {
        card.clear();
        const unsigned lists = 1 + up_to(4), nobody = lists;
        const unsigned shows = up_to(9) ? up_to(lists - 1) : nobody, reads = up_to(9) ? nobody : up_to(lists - 1), never_ends = up_to(9) ? nobody : up_to(lists - 1);
        const bool wanted = up_to(9) > 0, again = up_to(9) > 0;
        std::vector<unsigned> all, pass;
        std::uint64_t drawn = 0;
        std::size_t before = 0;
        unsigned display = 0;
        bool marked = false, broken = false;
        for (unsigned list = 0; list < lists; ++list) {
            const bool marks = up_to(2) > 0;
            if (marks) {
                if (!marked) before = all.size();
                marked = true;
                thread.begin_list([list, drawn](renderer::Backend &to, float share, renderer::FigureMask &figures) {
                    const bool continues = figures.drawn == drawn;
                    figures.drawn |= 1ull << list;
                    Numbers::send(to, share == 0.5f && continues ? names + list : 0);
                });
                drawn |= 1ull << list;
                pass.push_back(names + list);
            }
            const unsigned draws = up_to(3) ? up_to(40) : up_to(3000); // more than one piece of work now and then
            for (unsigned i = 0; i <= draws; ++i) {
                const unsigned number = static_cast<unsigned>(all.size()) + 1;
                const bool copies = list == shows && i == draws / 2;
                Numbers::send(thread, number, copies);
                all.push_back(number);
                if (!marks && marked) pass.push_back(number);
                if (copies && marked) display = number;
            }
            if (list == reads) thread.start_download({}), broken |= marked;
            if (marks && list == never_ends) broken = true; // a mistake in it
            else if (marks) thread.end_list();
            if (!up_to(3)) Sleep(1); // then the thread has nothing to do, and gets smaller pieces
        }
        std::vector<std::vector<unsigned>> passes(3);
        DrawingThread::Show show;
        // Sometimes the plan changes or a pass is cancelled. Exercise both
        // the prepared commands and the direct path through the same lists.
        if (field % 3 == 1) show.shares = {0.25f, 0.5f, 0.75f};
        if (field % 3 == 2) show.shares = {0.5f, 0.5f, 0.5f};
        if (wanted)
            show.draw = [&passes](const DrawingThread::Replay &replay) {
                for (auto &numbers : passes) {
                    Numbers to(numbers);
                    replay(to, 0.5f);
                }
            };
        if (again) show.next = [&] { kept_at = card.size(); }; // on the drawing thread, in the next field
        thread.finish_picture(std::move(show));
        std::size_t shown_at = 0;
        thread.run([&] { shown_at = card.size(); });
        CHECK(card == all && shown_at == all.size());
        CHECK(!kept || !marked || kept_at == before);
        const bool made = kept && marked && !broken && display && wanted;
        pass.push_back(display);
        for (const auto &numbers : passes) CHECK(made ? numbers == pass : numbers.empty());
        ++(made ? with : without);
        kept = again;
    }
    std::printf("between: %u fields with pictures in between, %u without\n", with, without);
    CHECK(with > 100 && without > 100);
}

// The card gets everything from its driver when the drawing thread has nothing left to do, but not after each piece of work: that would cost time as well.
void idle()
{
    Screen screen(hidden(1));
    Screen::Parts &p = *screen.parts_;
    DrawingThread &thread = p.drawing;
    unsigned calls = 0;
    thread.run([&] { thread.rests = [&calls, real = thread.rests] { ++calls, real(); }; });
    const auto done = [&thread] { // waits until it has nothing left to do
        while (true) {
            Sleep(1);
            const std::lock_guard hold(thread.lock_);
            if (thread.waiting_.empty() && thread.idle_)
                return;
        }
    };
    thread.later([] {});
    done();
    CHECK(calls == 0); // nothing has been drawn
    for (const bool more : {false, true}) {
        calls = 0;
        std::atomic<bool> goes_on{false};
        thread.flush_textures(); // stands for everything that is drawn
        thread.later([&goes_on] { goes_on.wait(false); });
        if (more)
            thread.flush_textures();
        thread.later([] {}); // comes while the first one is not finished yet
        goes_on = true, goes_on.notify_one();
        done();
        CHECK(calls == 1);
        thread.later([] {});
        done();
        CHECK(calls == 1); // nothing new has been drawn
    }

    // The game reads a picture back in each field and works on its next list then. That is not work of the card, and it does not say so.
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> picture, copy;
    thread.run([&] {
        ID3D11Device *const device = p.card.presenter->device();
        device->GetImmediateContext(&context);
        D3D11_TEXTURE2D_DESC form{8, 8, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &picture)));
        form.Usage = D3D11_USAGE_STAGING, form.BindFlags = 0, form.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &copy)));
    });
    double said = 0;
    unsigned answers = 0;
    constexpr DWORD pause = 12; // ms
    for (unsigned field = 0; field < 20; ++field) {
        thread.flush_textures();
        thread.later([&] {
            context->CopyResource(copy.Get(), picture.Get());
            D3D11_MAPPED_SUBRESOURCE bytes{};
            CHECK(SUCCEEDED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &bytes)));
            context->Unmap(copy.Get(), 0);
        });
        Sleep(pause);
        thread.later([&] {
            if (const double seconds = p.card.load.field_ends(p.card.presenter->device()).seconds; seconds >= 0)
                said += seconds, ++answers;
        });
    }
    thread.run([&] { context.Reset(), picture.Reset(), copy.Reset(); });
    CHECK(answers == 20 - CardLoad::most_on_their_way);
    std::printf("idle: %lu ms without work in each field, and the card has worked for %.3f ms, as it says\n", pause, said / answers * 1000);
    CHECK(said / answers * 1000 < pause / 2);
}

// Scripted input, with neither a keyboard nor a sound device. While the menu has the input no field may pass.
void menu()
{
    auto options = hidden(1);
    options.slanted = true;
    unsigned polls = 0;
    bool paused = false;
    Screen *screen = nullptr;
    options.menu_input = [&] {
        CHECK(hardware.fields() == 1);
        CHECK(paused == (polls != 0) && screen->waits_for_player() == paused);
        ++polls;
        return Menu::Input{.key = polls == 1 || polls == 4 ? "F1" : ""};
    };
    options.menu_pause = [&](bool stops) {
        CHECK(paused != stops);
        paused = stops;
    };
    platform::Settings player;
    player.slanted = options.slanted;
    options.player = &player;
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-test-" + std::to_string(GetCurrentProcessId()) + ".ini");
    std::ofstream(options.menu_file) << "[sound]\nvolume = 80  ; keep\n[game]\nquick_station = yes\n";
    unsigned pace = 0;
    options.sound_speed = [&](unsigned percent) { pace = percent; };
    const auto pause = options.menu_input;
    constexpr std::string_view presses[]{"F1", "Down", "Down", "Enter", "Left", "Escape", "Down", "Down", "Enter", "Left", "F1"};
    unsigned step = 0;
    options.menu_input = [&] {
        if (hardware.fields() == 1) return pause();
        CHECK(hardware.fields() == 2 && step < std::size(presses));
        return Menu::Input{.key = presses[step++]};
    };
    {
        Screen running(options);
        screen = &running;
        hardware.run_to(PictureClock::field_start(1));
        CHECK(polls == 4 && !paused && !running.waits_for_player());
        hardware.run_to(PictureClock::field_start(2));
        CHECK(!paused && pace == 75 && player.volume == 75);
    }
    const auto saved = platform::Settings::load(options.menu_file);
    CHECK(saved.volume == 75 && saved.quick_station && !saved.menu_hint);
    std::filesystem::remove(options.menu_file);
}

// One field of a game that shows a picture. The menu gets `keys` in it, one at each look, and `each` is called before that.
struct Player {
    platform::Settings settings;
    std::vector<std::string_view> keys;
    std::function<void(std::size_t look)> each;
    std::size_t looks = 0;

    Screen::Options with_menu(unsigned scale)
    {
        auto options = hidden(scale);
        options.player = &settings;
        options.menu_input = [this] {
            if (each) each(looks);
            return Menu::Input{.key = looks < keys.size() ? keys[looks++] : (++looks, "")};
        };
        return options;
    }
    void field(std::vector<std::string_view> presses = {}, std::function<void(std::size_t)> work = {})
    {
        keys = std::move(presses), each = std::move(work), looks = 0;
        hardware.picture_ = {};
        hardware.picture_[0] = 1; // a picture of 512 x 448
        hardware.picture_[7] = 8u << 9;
        hardware.picture_[8] = 652 | (50u << 12) | (511ull << 32) | (447ull << 44);
        hardware.run_to(PictureClock::field_start(hardware.fields() + 1));
    }
};

// The menu stays open for a while. What is drawn under it is no field of the game, so nobody may learn from it how fast the card is, and nothing may pile up.
void long_pause()
{
    Player player;
    Screen screen(player.with_menu(0));
    Screen::Parts &p = *screen.parts_;
    // The watchdog can see a draw at every look, even with the field number unchanged.
    for (unsigned i = 1; i <= 100; ++i) {
        p.both.menu_picture = i;
        CHECK(!screen.same_menu_picture());
    }
    CHECK(screen.same_menu_picture() && screen.same_menu_picture()); // still waiting for picture 100
    p.both.menu_picture = 101;
    CHECK(!screen.same_menu_picture());
    p.both.menu_picture = 0;
    CHECK(!screen.same_menu_picture() && !screen.same_menu_picture()); // waiting for input
    for (int i = 0; i < 8; ++i) player.field();
    screen.on_drawing_thread([] {});
    const auto pictures = p.game.asked_count, fields = p.card.card_fields;
    const double until = renderer::Presenter::now() + 0.7;
    player.field({"F1"}, [&](std::size_t look) {
        CHECK(p.game.menu.opened() == (look > 0) && p.game.asked_count - p.both.done_count <= 2);
        CHECK(p.both.menu_picture == 0);
        if (look && renderer::Presenter::now() > until) player.keys.resize(player.looks), player.keys.push_back("F1");
    });
    const auto under = p.game.asked_count - pictures - 1;
    for (int i = 0; i < 8; ++i) player.field();
    screen.on_drawing_thread([] {});
    std::size_t questions = 0; // to the card about one field
    for (const auto &field : p.card.load.parts_->fields) questions = std::max(questions, field.times.size());
    std::printf("long pause: %llu pictures under the menu, %llu fields of 9, and at most %zu questions about one of them\n", static_cast<unsigned long long>(under),
                static_cast<unsigned long long>(p.card.card_fields - fields), questions);
    CHECK(under > 10 && p.card.card_fields - fields == 9 && questions < 10);
}

// The card goes while the menu is open. It is drawn on with the next one, and the player only sees that it takes a moment.
void lost_in_the_menu()
{
    Player player;
    Screen screen(player.with_menu(1));
    Screen::Parts &p = *screen.parts_;
    player.field();
    bool painted = false, still_open = false;
    p.both.new_device = false;
    player.field({"F1"}, [&](std::size_t look) {
        if (look == 5) p.both.loses = true;
        if (!p.both.new_device) return;
        screen.on_drawing_thread([&] { painted = p.card.ink.has_value(); });
        still_open = p.game.menu.opened() && screen.waits_for_player();
        if (painted && player.keys.size() < 2) player.keys.resize(player.looks), player.keys.push_back("F1");
    });
    CHECK(painted && still_open && !p.game.menu.opened() && !screen.waits_for_player());
    player.field();
    std::puts("lost in the menu: the next card draws it");
}

// A card, or a Windows, on which nothing can be drawn over the picture. A menu that nobody sees would take the player's presses.
void not_painted()
{
    Player player;
    Screen screen(player.with_menu(1));
    Screen::Parts &p = *screen.parts_;
    player.field();
    const auto fail_to_paint = [&] {
        ID3D11Device *const device = p.card.presenter->device();
        const D3D11_TEXTURE2D_DESC form{64, 64, 1, 1, DXGI_FORMAT_R32G32B32A32_UINT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> view;
        CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &texture)) && SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, &view)));
        p.card.paint({{{{0, 0, 8, 8}, 0xffffffff}}, {}}, view.Get());
    };
    const auto lose_overlay = [&](std::string_view action, std::vector<std::string_view> keys) {
        player.field(std::move(keys), [&, action](std::size_t look) {
            CHECK(look < player.keys.size());
            if (look + 1 != player.keys.size()) return;
            CHECK(p.game.menu.listening_ && p.game.menu.listening_->name == action);
            screen.on_drawing_thread(fail_to_paint);
        });
        CHECK(!p.both.paints && !p.game.menu.opened());
    };
    // Lose the overlay while waiting for a new button for Cross. The next press belongs to the game.
    lose_overlay("cross", {"F1", "Down", "Down", "Down", "Enter", "Enter", "Down", "Down", "Enter", ""});
    Menu::Input next;
    next.devices.emplace_back().now.buttons = platform::button::square;
    p.game.menu.take(next);
    CHECK(p.game.menu.values.controller.buttons == player.settings.controller.buttons && !p.game.menu.changed() && !p.game.menu.holds());
    screen.on_drawing_thread([] {});
    const auto scale = p.card.scale;
    player.field({"F1"});
    CHECK(!p.game.menu.opened() && player.looks < 5 && p.card.troubles == 0 && p.card.scale == scale); // and the game goes on with the same renderer
    p.both.loses = true;
    player.field({"F1", "", "F1"});
    CHECK(p.both.paints); // the next card may be able to
    // A key may already be in the poll that discovers the failure.
    const auto keys_before = player.settings.keys;
    lose_overlay("left_stick_up", {"F1", "Down", "Down", "Down", "Enter", "Down", "Enter", "Enter", "Y"});
    CHECK(p.game.menu.values.keys == keys_before && player.settings.keys == keys_before);

    // The presenter also takes a card that Windows cannot draw letters on. That has to be said, and not end the program.
    ComPtr<ID3D11Device> plain;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &plain, nullptr, nullptr)));
    std::string refused;
    try {
        renderer::OverlayPainter painter(plain.Get());
    } catch (const std::exception &problem) {
        refused = problem.what();
    }
    CHECK(!refused.empty());
    std::puts("not painted: the game goes on without the menu");
}

// What the player changes is seen at once, under the open menu. A finer picture has to be drawn by the game first.
void live()
{
    Player player;
    player.settings.width = 1280, player.settings.height = 960; // larger than the window is, as on a small screen
    auto options = player.with_menu(1);
    player.settings.scale = 1;
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-live-" + std::to_string(GetCurrentProcessId()) + ".ini");
    std::ofstream(options.menu_file) << "[picture]\nwidth = 1280\nheight = 960\nscale = 1\n";
    {
        Screen screen(options);
        Screen::Parts &p = *screen.parts_;
        player.field();
        unsigned brightness = 0, scale = 0, drawn = 0;
        const std::vector<std::string_view> keys{"F1", "Down", "Enter", "Down", "Down", "Right", "Down", "Right", "Down", "Left", "", "", "F1"};
        player.field(keys, [&](std::size_t look) {
            if (look + 1 == keys.size()) screen.on_drawing_thread([&] { brightness = p.card.look.brightness, scale = p.card.requested, drawn = p.card.scale; });
        });
        std::printf("live: brightness %u, %u times the resolution wanted and %u drawn, smoother ground %u\n", brightness, scale, drawn, player.settings.slanted);
        CHECK(brightness == 95 && scale == 2 && drawn == 1);
        for (int i = 0; i < 3; ++i) player.field();
        bool slanted = false;
        screen.on_drawing_thread([&] { slanted = p.card.slanted; });
        CHECK(slanted && player.settings.slanted); // with the first picture after the menu
    }
    const auto saved = platform::Settings::load(options.menu_file);
    CHECK(saved.brightness == 95 && saved.scale == 2 && saved.slanted == player.settings.slanted);
    CHECK(saved.width == 1280 && saved.height == 960); // the window was smaller all the time, but nobody has asked for that
    std::filesystem::remove(options.menu_file);
}

// The card has no room for a second set of pictures. The player hears of it once, and neither the menu nor the file says that it is still on.
void refused()
{
    Player player;
    player.settings.slanted = true, player.settings.menu_hint = false;
    auto options = player.with_menu(1);
    options.slanted = true;
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-refused-" + std::to_string(GetCurrentProcessId()) + ".ini");
    std::ofstream(options.menu_file, std::ios::binary) << "[picture]\nslanted = yes ; mine\n";
    const auto words = platform::setting_words();
    const auto label = '"' + std::string(std::ranges::find(words, "slanted", &platform::SettingWord::name)->label) + '"';
    const auto in_file = [&](std::string_view line) {
        for (int i = 0; i < 500; ++i, Sleep(10)) {
            std::ifstream in(options.menu_file, std::ios::binary);
            if (std::string(std::istreambuf_iterator<char>(in), {}) == "[picture]\n" + std::string(line) + " ; mine\n") return true;
        }
        return false;
    };
    {
        Screen screen(options);
        Screen::Parts &p = *screen.parts_;
        const auto told = [&] { return std::ranges::any_of(p.game.menu.draw().text, [&](const auto &line) { return line.words.find(label) != line.words.npos; }); };
        player.field();
        CHECK(!told());
        screen.on_drawing_thread([&] { p.card.backend->slanted_problem_ = "no room, as the test wants it"; });
        player.field({"F1", "F1"}); // a hidden game only draws what lies under the menu
        screen.on_drawing_thread([&] { CHECK(!p.card.slanted); });
        player.field();
        CHECK(told() && !p.game.menu.values.slanted && !player.settings.slanted && in_file("slanted = no"));
        player.field({"F1", "Down", "Enter", "Down", "Down", "Down", "Right", "F1"}); // once more
        screen.on_drawing_thread([&] { CHECK(p.card.slanted); });
        CHECK(player.settings.slanted && in_file("slanted = yes"));
    }
    std::filesystem::remove(options.menu_file);
    std::puts("refused: the player hears of it, and it can be tried again");
}

// F9 saves the game's own view. Even with Smoother ground off, showing that
// capture on the screen would hide distant scenery for one field.
void scenery_only()
{
    Player player;
    player.settings.see_farther = true;
    player.settings.menu_hint = false;
    auto options = player.with_menu(1);
    options.see_farther = true;
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-scenery-" + std::to_string(GetCurrentProcessId()) + ".ini");
    std::ofstream(options.menu_file) << "[picture]\nsee_farther = yes\n";
    {
        Screen screen(options);
        Screen::Parts &p = *screen.parts_;
        player.field();
        screen.on_drawing_thread([&] {
            CHECK(!p.card.slanted && p.card.look.usual() && !p.card.can_show_capture());
            p.card.backend->slanted_problem_ = "no room for the display copy";
        });
        player.field({"F1", "F1"});
        screen.on_drawing_thread([&] { CHECK(p.card.can_show_capture()); });
        player.field();
        CHECK(!player.settings.see_farther && !p.game.menu.values.see_farther);
        // A delayed refusal can arrive just as the menu commits a
        // newer choice. Both views must agree even after a resize.
        p.both.refuses_slanted = true;
        player.settings.see_farther = p.game.menu.values.see_farther = true;
        screen.set_scenery(false, true);
        player.field();
        CHECK(!player.settings.see_farther && !p.game.menu.values.see_farther);
        screen.on_drawing_thread([&] { CHECK(!p.card.farther && !p.card.slanted); });
        screen.on_drawing_thread([&] {
            p.card.requested = 2;
            p.card.fit_scale();
            CHECK(!p.card.backend->filtered_);
        });
    }
    CHECK(!platform::Settings::load(options.menu_file).see_farther);
    std::filesystem::remove(options.menu_file);
}

// No picture of the game names the menu. So the first start does, and only that one. In a folder where nothing can be written that is no trouble of the player.
void told_once()
{
    const auto file = std::filesystem::temp_directory_path() / ("menu-told-" + std::to_string(GetCurrentProcessId()) + ".ini");
    const auto first_words = [](Screen &screen) {
        const auto text = screen.parts_->game.menu.draw().text;
        return text.empty() ? std::string() : text[0].words;
    };
    for (const bool first : {true, false}) {
        Player player;
        player.settings = platform::Settings::load(file);
        auto options = player.with_menu(1);
        options.menu_file = file;
        bool title = false;
        options.at_title = [&] { return title; };
        Screen screen(options);
        player.field();
        CHECK(first_words(screen) == (first ? "F1 opens the menu. On a controller, click the touchpad or press both sticks for a second." : ""));
        CHECK(!screen.parts_->game.menu.values.menu_hint && !player.settings.menu_hint);
        CHECK(player.settings.mods_hint == first);
        title = true;
        player.field();
        CHECK(first_words(screen) == (first ? "Mods: F1 opens the menu. On a controller, click the touchpad or press both sticks for a second." : ""));
        CHECK(!screen.parts_->game.menu.values.mods_hint && !player.settings.mods_hint);
    }
    std::filesystem::remove(file);

    Player player;
    auto options = player.with_menu(1);
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-no-folder-" + std::to_string(GetCurrentProcessId())) / "settings.ini";
    Screen screen(options);
    Screen::Parts &p = *screen.parts_;
    const auto fails = [&] {
        for (int i = 0; i < 1000 && !p.game.file.failed_; ++i) Sleep(10);
        CHECK(p.game.file.failed_);
        player.field();
        return first_words(screen);
    };
    player.field();
    CHECK(fails().starts_with("F1 opens the menu."));
    player.field({"F1", "Down", "Down", "Enter", "Left", "F1"});
    CHECK(fails() == "Your changes could not be saved. They count until you leave the game.");

    // A hidden game has no file and no player.
    Player nobody;
    Screen hidden_one(nobody.with_menu(1));
    nobody.field();
    CHECK(first_words(hidden_one).empty() && nobody.settings.menu_hint);
    std::puts("told once: the first start names the way into the menu");
}

// What Windows tells the window of a press, and what of it the game's thread gets to see while the menu is closed
void pressed()
{
    Player player;
    auto options = player.with_menu(1);
    Screen screen(options);
    auto &thread = screen.parts_->window;
    const auto press = [&](unsigned key, bool again = false) { SendMessageW(thread.window().handle(), WM_KEYDOWN, key, again ? 1 << 30 | 1 : 1); };
    const auto seen = [&] { return std::pair(std::string(std::exchange(thread.input_.key, {})), thread.input_.repeated); };
    press(VK_F9), press(VK_F9, true);
    CHECK(thread.marks.exchange(0) == 1);
    press('K');
    CHECK(seen().first.empty());
    press(VK_ESCAPE);
    CHECK(seen() == std::pair(std::string("Escape"), false));
    // The game's thread was busy, and Windows has repeated the key meanwhile. It is still a new press.
    press(VK_F1), press(VK_F1, true);
    CHECK(seen() == std::pair(std::string("F1"), false));
    press(VK_F1, true);
    CHECK(seen() == std::pair(std::string("F1"), true));
    thread.menu(true, player.settings);
    press(VK_F9);
    CHECK(thread.marks == 0 && seen().first == "F9"); // available for binding
    // Even a second key for a game action takes precedence over saving a picture.
    auto &walk = player.settings.keys[platform::Action::slowly];
    walk.push_back(VK_F9);
    thread.menu(false, player.settings);
    press(VK_F9);
    CHECK(thread.marks == 0 && seen().first.empty());
    walk.pop_back();
    thread.menu(false, player.settings);
    press(VK_F9), press(VK_F9, true);
    CHECK(thread.marks.exchange(0) == 1);
    // Whoever holds F9 for fast forward does not want a picture each time.
    player.settings.speed_key = "F9";
    thread.menu(false, player.settings);
    press(VK_F9);
    CHECK(thread.marks == 0);
    player.settings.speed_key = "Tab";
    player.settings.menu_key = "F9";
    thread.menu(false, player.settings);
    press(VK_F9);
    CHECK(thread.marks == 0 && seen().first == "F9");
    std::puts("pressed: what the window tells of the keys");
}

// The player closes the window while the menu is open: the game ends, and what was changed is kept.
void close_from_menu()
{
    Player player;
    Screen screen(player.with_menu(1));
    player.keys = {"F1", "Up", "Up", "Enter", "Down", "Enter"};
    player.each = [&](std::size_t look) { CHECK(look < player.keys.size()); };
    screen.wait_for_menu();
    CHECK(screen.closed() && !screen.start_again());
}

void full_screen_during_replay()
{
    Player player;
    player.settings.full_screen = false;
    auto options = player.with_menu(1);
    options.way_to_player = [] { return 0.4; };
    Screen screen(options);
    auto &p = *screen.parts_;
    p.window.window().events.full_screen(true); // Alt+Enter while the buttons of the earlier start play
    player.field();
    CHECK(!player.settings.full_screen);
    p.game.way_to_player = {};
    player.field();
    CHECK(player.settings.full_screen && p.game.menu.values.full_screen);
}

void close_during_replay()
{
    Player player;
    auto options = player.with_menu(1);
    options.way_to_player = [] { return 0.4; };
    options.sound_speed = [](unsigned) { CHECK(false); };
    player.settings.width = 1234;
    Screen screen(options);
    player.field({"F1", "Enter"}, [](std::size_t look) { CHECK(look < 2); });
    CHECK(player.looks == 2 && !screen.closed() && player.settings.width == 1234);
    try {
        player.field({"F1", "Down", "Enter"}, [](std::size_t look) { CHECK(look < 3); });
        CHECK(false);
    } catch (const std::runtime_error &) {
        CHECK(screen.closed() && !screen.start_again());
    }
}

void window_across_restart()
{
    std::shared_ptr<void> keep;
    HWND window;
    {
        Screen screen(hidden(1));
        window = screen.parts_->window.window().handle();
        keep = screen.keep_window();
    }
    CHECK(IsWindow(window));
    keep.reset();
    CHECK(!IsWindow(window));
}

void scripted_controller()
{
    Player player;
    auto options = player.with_menu(1);
    const auto script = std::filesystem::temp_directory_path() / ("menu-pad-" + std::to_string(GetCurrentProcessId()) + ".txt");
    std::ofstream(script) << hardware.fields() + 1 << " F1 pad:circle\n";
    auto read = menu_script(script);
    std::filesystem::remove(script);
    unsigned polls = 0;
    options.menu_input = [&] {
        CHECK(++polls <= 5); // an unplugged pad would reopen the menu and wait for ever
        return read();
    };
    Screen screen(options);
    player.field();
    player.field();
    player.field();
    CHECK(!screen.closed() && polls == 5);
}

void closed_in_the_menu()
{
    Player player;
    auto options = player.with_menu(1);
    options.menu_file = std::filesystem::temp_directory_path() / ("menu-closed-" + std::to_string(GetCurrentProcessId()) + ".ini");
    std::string said;
    {
        Screen screen(options);
        try {
            player.field({"F1", "Down", "Down", "Enter", "Left"}, [&](std::size_t look) {
                if (look == 8) screen.parts_->window.closed_ = true;
            });
        } catch (const std::exception &problem) {
            said = problem.what();
        }
    }
    CHECK(said == "the window has been closed" && player.looks == 9);
    CHECK(platform::Settings::load(options.menu_file).volume == 75);
    std::filesystem::remove(options.menu_file);
}

// The card has no room for something of the game. The pictures in between go first, then pictures of mods give way, and only when they have little left the game is
// drawn coarser.
void no_room()
{
    const auto folder = std::filesystem::temp_directory_path() / ("no-room-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    constexpr unsigned count = 13, side = 1024; // each of the pictures has 5.3 MB with its smaller sizes
    const auto picture = renderer::packed_png(side, side, std::vector<std::uint8_t>(std::size_t{side} * side * 4, 255));
    std::vector<renderer::TextureName> names;
    for (unsigned i = 0; i < count; ++i) {
        names.push_back({{i + 1, 0}, 64, 64, renderer::Format::C32, 0});
        std::ofstream(folder / (text_of(names.back()) + ".png"), std::ios::binary).write(reinterpret_cast<const char *>(picture.data()), static_cast<std::streamsize>(picture.size()));
    }
    {
        auto options = hidden(2);
        options.replacements = std::make_shared<renderer::Replacements>(renderer::Replacements::Options{{folder}, {}, {}});
        auto &pictures = *options.replacements;
        Screen screen(options);
        Screen::Parts &p = *screen.parts_;
        oddities.go_on([](const std::string &) {}); // as it is for players: Direct3D gets another chance
        screen.on_drawing_thread([&] {
            field_ends(screen);
            p.extra.save_for_extras(0);
            CHECK(p.extra.saved && p.card.backend->replay() && p.card.scale == 2);
            p.both.full = true;
            field_ends(screen), field_ends(screen);
            p.extra.save_for_extras(3);
            CHECK(!p.extra.saved && !p.card.backend->replay() && p.card.scale == 2);
            p.extra.no_room = p.extra.extra_failed = false; // a card with more room again
            p.extra.save_for_extras(4);
            CHECK(p.extra.saved && p.card.backend->replay());
            p.extra.leave_out(std::runtime_error("as the test wants it"));
            CHECK(!p.card.backend->replay() && !p.extra.extra_failed && p.extra.gives_up.exchange(false));
            p.extra.saved = false;
        });
        const std::vector<std::uint8_t> texels(64 * 64 * 4, 128);
        screen.on_drawing_thread([&] {
            for (const auto &name : names)
                (void)pictures.find(*pictures.texture(name, texels), {});
        });
        for (int i = 0; i < 3000 && pictures.stock().busy; ++i)
            Sleep(10);
        const auto before = pictures.stock();
        p.both.full = true;
        unsigned with = 0, without = 0;
        screen.on_drawing_thread([&] { field_ends(screen), field_ends(screen), with = p.card.scale; });
        const auto after = pictures.stock();
        p.both.full = true;
        screen.on_drawing_thread([&] { field_ends(screen), field_ends(screen), without = p.card.scale; });
        oddities.be_strict();
        std::printf("no room: %zu pictures with %llu MB, then a limit of %llu MB and still %ux, then %ux\n", before.pictures, static_cast<unsigned long long>(before.bytes >> 20),
                    static_cast<unsigned long long>(after.limit >> 20), with, without);
        CHECK(before.pictures == count && before.limit > before.bytes && after.limit == before.bytes / 2 && with == 2 && without == 1);
    }
    std::filesystem::remove_all(folder);
}

// The card is lost. What pictures of mods have on it goes with everything else, although another thread has it.
void lost_with_pictures()
{
    struct Note final : IUnknown { // that the card has until it is gone
        std::atomic<ULONG> holders{1};
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **) override { return E_NOINTERFACE; }
        ULONG STDMETHODCALLTYPE AddRef() override { return ++holders; }
        ULONG STDMETHODCALLTYPE Release() override { return --holders; }
    } note;
    const auto folder = std::filesystem::temp_directory_path() / ("lost-card-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    const renderer::TextureName name{{1, 0}, 64, 64, renderer::Format::C32, 0};
    const std::vector<std::uint8_t> texels(64 * 64 * 4, 128);
    const auto picture = renderer::packed_png(64, 64, texels);
    std::ofstream(folder / (text_of(name) + ".png"), std::ios::binary).write(reinterpret_cast<const char *>(picture.data()), static_cast<std::streamsize>(picture.size()));
    {
        auto options = hidden(1);
        options.replacements = std::make_shared<renderer::Replacements>(renderer::Replacements::Options{{folder}, {}, {}});
        auto &pictures = *options.replacements;
        Screen screen(options);
        Screen::Parts &p = *screen.parts_;
        const auto shows = [&] { return pictures.find(*pictures.texture(name, texels), {}) != nullptr; };
        const auto until = [](const auto &there) {
            for (int i = 0; i < 1000 && !there(); ++i) Sleep(10);
            return there();
        };
        screen.on_drawing_thread([&] {
            CHECK(until(shows));
            const GUID key{0x6b5c2f0e, 0x1d5a, 0x4d0f, {0x9a, 0x3e, 0x41, 0x45, 0x33, 0x70, 0x69, 0x63}};
            CHECK(SUCCEEDED(p.card.presenter->device()->SetPrivateDataInterface(key, &note)) && note.holders == 2);
            p.card.leave_card();
            CHECK(until([&] { return note.holders == 1; }) && !shows());
            p.card.make_device(true);
            field_ends(screen);
            CHECK(p.card.backend && until(shows));
        });
    }
    std::filesystem::remove_all(folder);
    std::puts("lost with pictures: they are on the next card");
}

// What could not be written goes along with the next change, but not what has changed without the menu in between: the player has dragged the window.
void written_later()
{
    const auto folder = std::filesystem::temp_directory_path() / ("menu-file-" + std::to_string(GetCurrentProcessId()));
    const platform::Settings first;
    auto second = first;
    second.volume = 40;
    auto smaller = second;
    smaller.width = 640, smaller.height = 480;
    auto third = smaller;
    third.brightness = 90;
    const auto until = [](const auto &there) {
        for (int i = 0; i < 1000 && !there(); ++i) Sleep(10);
        return there();
    };
    {
        MenuFile file(folder / "settings.ini"); // a folder that is not there
        file.save(first, second);
        CHECK(until([&] { return file.failed_.load(); }));
        CHECK(file.failed() && !file.failed()); // said once
        std::filesystem::create_directories(folder);
        file.save(smaller, third);
        CHECK(until([&] { return std::filesystem::exists(folder / "settings.ini"); }));
    }
    const auto saved = platform::Settings::load(folder / "settings.ini");
    CHECK(saved.volume == 40 && saved.brightness == 90 && saved.width == first.width && saved.height == first.height);
    std::filesystem::remove_all(folder);
}

// "Start again now" and "Close the game" behind a change that is not in the settings file: the player hears it once, and the second time it is his wish.
void unsaved()
{
    for (const bool closes : {false, true})
        for (const bool locked : {false, true}) {
            const auto folder = std::filesystem::temp_directory_path() / ("menu-unsaved-" + std::to_string(GetCurrentProcessId()));
            std::filesystem::create_directories(folder / "mods/one");
            std::ofstream(folder / "mods/one/mod.json") << R"({ "format": 1, "id": "one", "name": "One", "version": "1.0.0", "game": "ape-escape-3" })";
            const auto ini = folder / "settings.ini";
            std::ofstream(ini) << "[sound]\nvolume = 80\n";
            const mods::Wish wish{.on = true, .players = folder / "mods", .ours = {}, .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
            const mods::List running = mods::read_list(wish);
            if (locked) CHECK(SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_READONLY));
            Player player;
            player.settings.menu_hint = player.settings.mods_hint = false;
            auto options = player.with_menu(1);
            options.menu_file = ini;
            options.mods = &running, options.mod_folders = &wish;
            {
                Screen screen(options);
                Screen::Parts &p = *screen.parts_;
                player.field();
                bool first = true;
                const auto ask = [&](std::vector<std::string_view> keys) {
                    if (closes) keys = first ? std::vector<std::string_view>{"F1", "Down", "Down", "Enter", "Left", "Escape", "End", "Up", "Enter", "Down", "Enter", "", "", ""}
                                             : std::vector<std::string_view>{"F1", "End", "Up", "Enter", "Down", "Enter", "", "", ""};
                    first = false;
                    try {
                        player.field(keys);
                    } catch (const std::exception &) { // the game ends, as with a closed window
                        CHECK(screen.closed());
                    }
                };
                ask({"F1", "Down", "Down", "Enter", "Left", "Escape", "Down", "Down", "Down", "Enter", "Enter", "Enter", "End", "Enter", "Down", "Enter", "", "", ""});
                CHECK(player.settings.volume == 75 && screen.closed() == !locked && screen.start_again() == (!locked && !closes));
                if (locked) {
                    player.field(), player.field();
                    CHECK(p.game.menu.notice_ == "Your changes could not be saved. They count until you leave the game.");
                    if (closes) {
                        // The warning was for 75. A new edit must get its own warning before we allow a second exit.
                        first = true;
                        ask({});
                        CHECK(player.settings.volume == 70 && !screen.closed());
                    }
                    ask({"F1", "Down", "Down", "Down", "Down", "Down", "Enter", "End", "Enter", "Down", "Enter", "", "", ""});
                    CHECK(screen.closed() && screen.start_again() == !closes);
                }
            }
            CHECK(platform::Settings::load(ini).volume == (locked ? 80 : 75));
            SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
            std::filesystem::remove_all(folder);
        }
}

} // namespace

int main(int count, char **words)
{
    const std::string_view part = count > 1 ? words[1] : "";
    claim_address_space();
    if (part == "menu")
        menu(), live(), refused(), scenery_only(), told_once(), pressed(), closed_in_the_menu(), close_from_menu(), written_later(), unsaved(), window_across_restart(), scripted_controller(), full_screen_during_replay(), close_during_replay();
    else if (part == "menu_open")
        long_pause(), lost_in_the_menu(), not_painted();
    else if (part == "finer")
        finer(), hard_end(), brought_back();
    else if (part == "fetched_later")
        fetched_later();
    else if (part == "european")
        european(960, 720), european(960, 681), european(600, 720);
    else if (part == "restored")
        restored(0), restored(0.03), no_room(), lost_with_pictures();
    else if (part == "idle")
        idle();
    else if (part == "between") {
        try {
            scenery_levels(), between(), monitor_changes();
        } catch (const std::exception &error) {
            return std::puts(error.what()), 1;
        }
    }
    else if (part == "end" || part == "end_with_failure")
        end(count > 2 ? words[2] : (std::string(part) + ".log").c_str(), part != "end");
    else
        return std::puts("screen_tests finer | fetched_later | european | restored | idle | between | menu | menu_open | end [log] | end_with_failure [log]"), 2;
}
