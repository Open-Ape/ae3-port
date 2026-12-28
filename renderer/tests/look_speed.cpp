// Short, offscreen measurements. A single inclined surface covers the whole screen, then the finished picture is shown.
//   look_speed [any|warp|intel|nvidia]
#include "device.h"
#include "d3d11.h"

#include <algorithm>
#include <array>
#include <iostream>

namespace {

using namespace renderer;
using Television = Look::Television;

class Timer {
public:
    explicit Timer(ID3D11Device* device) {
        device->GetImmediateContext(&context_);
        const D3D11_QUERY_DESC clock{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, mark{D3D11_QUERY_TIMESTAMP, 0};
        succeed(device->CreateQuery(&clock, &clock_), "clock");
        succeed(device->CreateQuery(&mark, &begin_), "begin");
        succeed(device->CreateQuery(&mark, &end_), "end");
    }

    template <class Work> double median(Work work) {
        std::array<double, 9> times{};
        for (unsigned i = 0; i < 2; ++i) work();
        for (auto& time : times) {
            context_->Begin(clock_.Get());
            context_->End(begin_.Get());
            work();
            context_->End(end_.Get());
            context_->End(clock_.Get());
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT ticks;
            UINT64 first, last;
            read(clock_.Get(), ticks);
            read(begin_.Get(), first);
            read(end_.Get(), last);
            if (ticks.Disjoint || !ticks.Frequency || last < first) throw std::runtime_error("the clock changed during the test");
            time = 1000.0 * static_cast<double>(last - first) / static_cast<double>(ticks.Frequency);
        }
        std::ranges::sort(times);
        return times[times.size() / 2];
    }

private:
    template <class Result> void read(ID3D11Query* query, Result& result) {
        HRESULT answer;
        while ((answer = context_->GetData(query, &result, sizeof result, 0)) == S_FALSE) Sleep(0);
        succeed(answer, "reading the clock");
    }
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11Query> clock_, begin_, end_;
};

void measure(ID3D11Device* device) {
    Timer timer(device);
    Memory memory;
    State s;
    s.frame.width64 = 8;
    s.scissor = {0, 0, 511, 447};
    s.smooth = true;
    auto& t = s.texture;
    t.block = 8192;
    t.width64 = 4;
    t.log2_width = t.log2_height = 8;
    t.on = t.use_alpha = t.linear = true;
    for (unsigned y = 0; y < 256; ++y)
        for (unsigned x = 0; x < 256; ++x)
            memory.write(Format::C32, t.block, 4, x, y, 0x80000000 | ((x ^ y) * 0x010101));
    std::array<Vertex, 4> points{};
    for (unsigned i = 0; i < 4; ++i) {
        auto& v = points[i];
        v.x = (i & 1) ? 512 * 16 : 0;
        v.y = (i & 2) ? 448 * 16 : 0;
        v.q = (i & 2) ? 1.0f : 0.125f;
        v.s = (i & 1) ? 4 * v.q : 0;
        v.t = (i & 2) ? 24.0f : 0;
        v.r = v.g = v.b = v.a = 128;
    }
    constexpr std::uint32_t indices[]{0, 1, 2, 2, 1, 3};
    Direct3D11 card(device, memory, 3, false);
    for (const unsigned limit : {0, 2, 4, 8, 16}) {
        card.set_slanted(limit);
        const auto time = timer.median([&] { card.draw({Kind::triangles, Path::program, s, points, indices}); });
        std::printf("slanted %2u   %8.4f ms\n", limit, time);
    }
    card.set_slanted(0);
    Screen to(device, 1920, 1440);
    const Display display{{0, 8, Format::C32, 0, 0, 512, 448}};
    const auto show = [&](const char* name, Look look) {
        const auto time = timer.median([&] { card.show(display, to.view.Get(), {0, 0, to.width, to.height}, look); });
        std::printf("%-12s %8.4f ms\n", name, time);
    };
    show("usual", {});
    show("brightness", {.brightness = 125});
    show("contrast", {.contrast = 115});
    show("colour", {.colour = 120});
    show("soft", {.television = Television::soft});
    show("lines", {.television = Television::lines});
    show("curved", {.television = Television::curved});
}

} // namespace

int main(int argc, char** argv) try {
    std::string name;
    const auto device = make_device(argc > 1 ? argv[1] : "any", false, &name);
    std::cout << name << ", median of nine, 1536 x 1344 to 1920 x 1440\n";
    measure(device.Get());
    return 0;
} catch (const std::exception& problem) {
    std::cerr << problem.what() << '\n';
    return 1;
}
