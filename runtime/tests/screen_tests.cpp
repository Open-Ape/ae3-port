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

// The renderer is made anew for a finer picture. That has to happen while the game draws nothing, not in the first field of the stage that comes then.
void finer()
{
    Screen screen(hidden(0));
    screen.on_drawing_thread([&] {
        Screen::Parts &p = *screen.parts_;
        for (std::size_t i = 0; i <= CardLoad::most_on_their_way; ++i)
            field_ends(screen);
        p.fineness.new_card(true);
        CHECK(p.scale == 1 && p.wanted > 1);
        for (int i = 0; i < 30 + 20 * 60; ++i) // the card has a lot of time to spare
            p.fineness.field({0.0005, 1, p.wanted, 200, false});
        for (int i = 0; i < 5; ++i)
            field_ends(screen);
        const unsigned before = p.scale;
        renderer::State state{};
        state.frame = {0, 8, renderer::Format::C32, 0};
        state.depth = {128, renderer::Format::Z24, renderer::DepthTest::always, false};
        state.scissor = {0, 0, 511, 447};
        const renderer::Vertex corners[]{{0, 0}, {32 * 16, 16 * 16, 0, 128, 128, 128, 128}};
        const std::uint32_t both[]{0, 1};
        p.backend->draw({renderer::Kind::sprites, renderer::Path::list, state, corners, both});
        const auto *const renderer = p.backend.get();
        field_ends(screen);
        std::printf("finer: %ux, after five empty fields %ux, after the first picture of a stage %ux\n", 1u, before, p.scale);
        CHECK(before == p.wanted && p.scale == before && p.backend.get() == renderer);
    });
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
        // Two seconds with a little too much work, and most of a third one. With one very bad field, that one is too much as well
        for (std::size_t i = 0; i < 30 + 3 * 60 - CardLoad::most_on_their_way; ++i)
            p.fineness.field({0.0123, before, before, 200, false});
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
        CHECK(p.unseen == 0); // and what comes now counts
    });
}

// The times that are told at the end are those of all pictures, also of the last one.
void end(const char *file)
{
    open_log(file);
    {
        auto options = hidden(1);
        options.pictures = "screen_tests", options.every = 1000;
        const Screen screen(options);
        hardware.run_to(PictureClock::field_start(CardLoad::most_on_their_way + 1)); // the first answer comes with the last field
    }
    std::ifstream log(file);
    bool told = false;
    for (std::string line; std::getline(log, line);)
        told |= line.find("The graphics card has worked") != std::string::npos;
    std::printf("end: the time of the card is %s\n", told ? "told" : "missing");
    CHECK(told);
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
            if (const double seconds = p.load.field_ends(p.presenter->device()); seconds >= 0)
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
        finer();
    else if (part == "restored")
        restored(0), restored(0.03);
    else if (part == "idle")
        idle();
    else if (part == "end")
        end(count > 2 ? words[2] : "screen_tests.log");
    else
        return std::puts("screen_tests finer | restored | idle | end [log]"), 2;
}
