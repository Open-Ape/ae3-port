// The program's window with its drawing thread, without a game: hidden, and with the processor as the card. One part at a time, named by the first argument.
#include "check.h"
#include "clock.h"
#include "hardware.h"
#include "log.h"
#include "memory.h"
#include "program/screen.cpp" // its inside is of interest here

#include <fstream>
#include <string_view>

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
    screen.parts_->load.work_begins(screen.parts_->presenter->device());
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
    p.backend->draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
}

// An integrated card that has had a lot of time to spare for 20 seconds. The picture may be finer as soon as the game draws nothing for five fields. On the drawing thread
void has_time(Screen &screen)
{
    Screen::Parts &p = *screen.parts_;
    for (std::size_t i = 0; i <= CardLoad::most_on_their_way; ++i)
        field_ends(screen);
    p.fineness.new_card(true);
    CHECK(p.scale == 1 && p.wanted > 1);
    for (int i = 0; i < 30 + 20 * 60; ++i)
        p.fineness.ends(200, p.wanted), p.fineness.done({0.0005, 1, 200});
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
        const unsigned before = p.scale;
        sprite(p);
        const auto *const renderer = p.backend.get();
        field_ends(screen);
        std::printf("finer: %ux, after five empty fields %ux, after the first picture of a stage %ux\n", 1u, before, p.scale);
        CHECK(before == p.wanted && p.scale == before && p.backend.get() == renderer);
    });
}

// The last pictures of a stage were hard to draw. The card says so when the game draws nothing any more, and that still counts.
void hard_end()
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        has_time(screen);
        ComPtr<ID3D11DeviceContext> context;
        p.presenter->device()->GetImmediateContext(&context);
        double took = 0;
        for (int i = 0; i < 3; ++i) {
            for (int draws = 0; draws < 100; ++draws)
                sprite(p);
            context->Flush();
            Sleep(5); // it needs longer because of that, as its clock sees it
            field_ends(screen);
        }
        for (int i = 0; i < 10; ++i) {
            field_ends(screen);
            if (i < 3)
                took += p.card_now / 3;
        }
        std::printf("hard end: %.2f ms for each of the last pictures, and %ux afterwards\n", took * 1000, p.scale);
        CHECK(took > 0.00225 && p.scale == 1); // twice as fine it would be more than 9 ms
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
        CHECK(p.scale == 1); // nobody sees it
        p.window.window().minimized_ = false;
        for (int i = 0; i < 3; ++i)
            sprite(p), field_ends(screen);
        for (int i = 0; i < 4; ++i)
            field_ends(screen);
        CHECK(p.scale == 1);
        field_ends(screen);
        std::printf("brought back: %ux after five empty fields\n", p.scale);
        CHECK(p.scale == p.wanted);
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
                p.options.scale = p.scale == 2 ? 3 : 2, screen.fit_scale();
            if (device)
                screen.make_device(true);
        });
        const auto fetched = p.drawing.finish_download();
        std::printf("fetched later: %s in between, now %ux, %zu of %zu bytes\n", between, p.scale, fetched.size(), data.size());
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
        p.backend->draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
        std::array<std::uint64_t, 15> registers{};
        registers[0] = 1;
        registers[7] = 8u << 9;
        registers[8] = 684 | (66u << 12) | (4u << 23) | (2559ull << 32) | (511ull << 44); // as the game sets it
        screen.draw(true, false, registers, false, renderer::Form::normal, {});
        const auto surface = p.presenter->begin(renderer::Form::normal);
        const auto display = renderer::decode_display({registers[0], 0, registers[7], registers[8], 0, 0, true});
        CHECK(display.picture.width == 512 && display.picture.height == 512 && display.right == 0 && display.down == 0);
        p.backend->show(display, surface.view, surface.picture);
        const auto image = read_back(p.presenter->device(), surface.texture);
        const auto is_lit = [&](std::uint32_t x, std::uint32_t y) { return image.rgba[(std::size_t{y} * image.width + x) * 4] > 100; };
        const auto &place = surface.picture;
        const std::uint32_t end = place.y + place.height, band = place.y + place.height * 496 / 512;
        std::printf("european: %u x %u at %u, %u in a window of %u x %u, the last sixteen of 512 lines begin at %u\n", place.width, place.height, place.x, place.y, image.width, image.height, band);
        for (const std::uint32_t x : {place.x + 2, place.x + place.width / 2, place.x + place.width - 3})
            CHECK(is_lit(x, end - 2) && is_lit(x, band + 4) && !is_lit(x, band - 4) && !is_lit(x, place.y + 2));
        CHECK(place.x < 3 || (!is_lit(place.x - 3, end - 2) && !is_lit(image.width - place.x + 2, end - 2)));
        p.presenter->present(true);
    });
    PictureClock::set(PictureClock::Standard::ntsc);
}

// The card answers some fields later. What it says about a window that was minimized then does not count for the picture that is seen now.
void restored(double pause)
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        p.fineness.new_card(false);
        for (std::size_t i = 0; i <= CardLoad::most_on_their_way; ++i)
            field_ends(screen);
        p.fineness.new_card(false);
        const unsigned before = p.scale;
        CHECK(before > 1);
        // Two seconds with a little too much work, and most of a third one, which ends with the answers that come after that. With one very bad field it is too much as well
        for (std::size_t i = 0; i < 30 + 3 * 60 - 2 * CardLoad::most_on_their_way; ++i)
            p.fineness.done({0.0132, before, 200});
        p.window.window().minimized_ = true;
        for (std::size_t i = 0; i < CardLoad::most_on_their_way; ++i) {
            if (i + 1 == CardLoad::most_on_their_way && pause > 0) {
                ComPtr<ID3D11DeviceContext> context;
                p.presenter->device()->GetImmediateContext(&context);
                context->Flush();
                Sleep(static_cast<DWORD>(pause * 1000));
            }
            field_ends(screen);
        }
        CHECK(p.fineness.most() >= before);
        p.window.window().minimized_ = false;
        double longest = 0;
        for (std::size_t i = 0; i < 2 * CardLoad::most_on_their_way; ++i)
            field_ends(screen), longest = std::max(longest, p.card_now);
        std::printf("restored: the card says up to %.1f ms about the time without a picture, %ux before and %ux afterwards\n", longest * 1000, before, p.scale);
        CHECK(p.scale == before && (pause == 0 || longest > pause / 2));
    });
}

// The times that are told at the end are those of all pictures, also of the last one, and also if the last list behind it fails.
void end(const char *file, bool fails)
{
    open_log(file);
    {
        auto options = hidden(1);
        options.pictures = "screen_tests", options.every = 1000;
        const Screen screen(options);
        hardware.run_to(PictureClock::field_start(CardLoad::most_on_their_way));
        screen.parts_->drawing.later([] { Sleep(100); });
        hardware.run_to(PictureClock::field_start(CardLoad::most_on_their_way + 1)); // the first answer comes with the last field
        if (fails)
            graphics.post([] { throw std::runtime_error("the last list fails"); });
    }
    std::ifstream log(file);
    bool told = false, failed = false;
    for (std::string line; std::getline(log, line);)
        told |= line.find("The graphics card has worked") != std::string::npos, failed |= line.find("the last list fails") != std::string::npos;
    std::printf("end: the time of the card is %s%s\n", told ? "told" : "missing", failed ? ", and what has failed" : "");
    CHECK(told && failed == fails);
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
        ID3D11Device *const device = p.presenter->device();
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
            if (const double seconds = p.load.field_ends(p.presenter->device()).seconds; seconds >= 0)
                said += seconds, ++answers;
        });
    }
    thread.run([&] { context.Reset(), picture.Reset(), copy.Reset(); });
    CHECK(answers == 20 - CardLoad::most_on_their_way);
    std::printf("idle: %lu ms without work in each field, and the card has worked for %.3f ms, as it says\n", pause, said / answers * 1000);
    CHECK(said / answers * 1000 < pause / 2);
}

} // namespace

int main(int count, char **words)
{
    const std::string_view part = count > 1 ? words[1] : "";
    claim_address_space();
    if (part == "finer")
        finer(), hard_end(), brought_back();
    else if (part == "fetched_later")
        fetched_later();
    else if (part == "european")
        european(960, 720), european(960, 681), european(600, 720);
    else if (part == "restored")
        restored(0), restored(0.03);
    else if (part == "idle")
        idle();
    else if (part == "end" || part == "end_with_failure")
        end(count > 2 ? words[2] : (std::string(part) + ".log").c_str(), part != "end");
    else
        return std::puts("screen_tests finer | fetched_later | european | restored | idle | end [log] | end_with_failure [log]"), 2;
}
