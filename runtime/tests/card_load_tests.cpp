// The limit for the work of the graphics card, and the choice of how fine the picture is. The processor draws here (WARP), so no card is needed.
#include "check.h"

#include "program/card_load.h"

#include <d3d11_1.h> // brings the d3d11.h of Windows; by its own name the one of the renderer would be found
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

double now()
{
    LARGE_INTEGER count, second;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&second);
    return static_cast<double>(count.QuadPart) / static_cast<double>(second.QuadPart);
}

// A game whose fields need `a_point` seconds for each multiple of its points, and `rest` seconds besides
struct Game {
    double a_point, rest = 0;
    ae3::Fineness fineness{};
    unsigned scale = 0, changes = 0;
    void play(double seconds, unsigned wanted)
    {
        for (int field = 0; field < static_cast<int>(seconds * 60); field++) {
            const unsigned next = std::min(wanted, fineness.most());
            changes += next != scale;
            scale = next;
            fineness.field(rest + a_point * scale * scale, scale, wanted);
        }
    }
};

void choice()
{
    Game strong{.a_point = 0.0002};
    strong.fineness.new_card(false);
    strong.play(1, 6);
    CHECK(strong.scale == 6 && strong.changes == 1); // at once as fine as the window needs
    strong.play(600, 6);
    CHECK(strong.scale == 6 && strong.changes == 1);

    // The integrated card of a laptop: 11.6 ms at three times the resolution
    Game laptop{.a_point = 0.0116 / 9};
    laptop.fineness.new_card(true);
    laptop.play(1, 3);
    CHECK(laptop.scale == 1);
    laptop.play(10, 3);
    CHECK(laptop.scale == 2); // three times would come too near to the limit
    laptop.play(600, 3);
    CHECK(laptop.scale == 2 && laptop.changes == 2);
    laptop.a_point *= 2.5; // a large stage: 12.9 ms
    laptop.play(6, 3);
    CHECK(laptop.scale == 1);
    laptop.a_point /= 2.5;
    laptop.play(600, 3);
    CHECK(laptop.scale == 1 && laptop.changes == 3); // it does not go up and down with every stage

    Game slow{.a_point = 0.003};
    slow.fineness.new_card(false);
    slow.play(1.6, 6); // far too much is noticed at once
    CHECK(slow.scale == 1);
    slow.a_point = 0.05; // nothing helps
    slow.play(100, 6);
    CHECK(slow.scale == 1 && slow.changes == 2);

    Game sleepy{.a_point = 0.0005}; // a card that saves energy, for two seconds at 14 ms
    sleepy.fineness.new_card(false);
    sleepy.rest = 0.009;
    sleepy.play(2.4, 3);
    sleepy.rest = 0;
    sleepy.play(60, 3);
    CHECK(sleepy.scale == 3 && sleepy.changes == 1);

    Game window{.a_point = 0.0005}; // the window becomes larger
    window.fineness.new_card(true);
    window.play(30, 2);
    CHECK(window.scale == 2);
    window.play(30, 4);
    CHECK(window.scale == 4);
    ae3::Fineness silent; // a card that says nothing about its time gets what the window needs
    silent.new_card(false);
    for (int i = 0; i < 10000; i++)
        silent.field(-1, 4, 4);
    CHECK(silent.most() >= 4);
}

void limit()
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)));
    D3D11_TEXTURE2D_DESC form{4096, 4096, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D> one, other;
    CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &one)) && SUCCEEDED(device->CreateTexture2D(&form, nullptr, &other)));
    ae3::CardLoad load;
    std::vector<ComPtr<ID3D11Query>> ends;
    double said = 0;
    const double began = now();
    constexpr unsigned fields = 40;
    for (unsigned field = 0; field < fields; field++) {
        for (int piece = 0; piece < 3; piece++) {
            load.work_begins(device.Get());
            context->CopyResource(piece & 1 ? one.Get() : other.Get(), piece & 1 ? other.Get() : one.Get());
            if (piece < 2) // the end of a field is said inside of a piece
                load.work_ends();
        }
        const D3D11_QUERY_DESC event{D3D11_QUERY_EVENT, 0};
        CHECK(SUCCEEDED(device->CreateQuery(&event, &ends.emplace_back())));
        context->End(ends.back().Get());
        const double seconds = load.field_ends(device.Get());
        load.work_ends();
        CHECK(field < ae3::CardLoad::most_on_their_way ? seconds < 0 : seconds > 0);
        said += std::max(0.0, seconds);
        BOOL done = FALSE;
        if (field >= ae3::CardLoad::most_on_their_way)
            CHECK(context->GetData(ends[field - ae3::CardLoad::most_on_their_way].Get(), &done, sizeof done, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK);
    }
    const double took = now() - began;
    std::printf("%u fields in %.0f ms, of them %.0f in which the card has worked, as it says\n", fields, took * 1000, said * 1000);
    CHECK(said > 0 && said < took * 1.05);
    load.forget();
    CHECK(load.field_ends(device.Get()) < 0); // begins again
}

} // namespace

int main()
{
    choice();
    limit();
    std::puts("card: good");
}
