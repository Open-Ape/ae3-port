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
    bool film = false;
    int late_from = 100, one_late_in = 0; // beginning with this scale, one field in so many comes late
    int loads = 5;                        // every so many seconds: then it draws nothing for ten fields
    int fields = 0;
    void play(double seconds, unsigned wanted)
    {
        for (int field = 0; field < static_cast<int>(seconds * 60); field++, fields++) {
            const unsigned next = std::min(wanted, fineness.most());
            changes += next != scale;
            scale = next;
            const bool late = one_late_in && static_cast<int>(scale) >= late_from && field % one_late_in == 0;
            const unsigned draws = film ? fields % 2 * 4 : loads && fields % (60 * loads) < 10 ? 0 : 200;
            fineness.field({rest + a_point * scale * scale, scale, wanted, draws, late});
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
    laptop.play(19, 3);
    CHECK(laptop.scale == 1);
    laptop.play(8, 3);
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

    Game film{.a_point = 0.0001}; // a film says nothing about the stage after it
    film.fineness.new_card(true);
    film.film = true;
    film.play(120, 3);
    CHECK(film.scale == 1 && film.changes == 1);
    film.film = false, film.a_point = 0.004;
    film.play(120, 3);
    CHECK(film.scale == 1 && film.changes == 1);
    film.a_point = 0.0005;
    film.play(12, 3);
    film.film = true; // another film in between
    film.play(60, 3);
    CHECK(film.scale == 1);
    film.film = false;
    film.play(15, 3);
    CHECK(film.scale == 3 && film.changes == 2); // in one step

    Game waits{.a_point = 0.0005, .loads = 0}; // the change comes when the game draws nothing. Every other field of a film is empty, which is not meant
    waits.fineness.new_card(true);
    waits.play(300, 3);
    waits.film = true;
    waits.play(60, 3);
    waits.film = false;
    waits.play(10, 3);
    CHECK(waits.scale == 1);
    waits.loads = 5;
    waits.play(5, 3);
    CHECK(waits.scale == 3 && waits.changes == 2);

    // The main menu is easy to draw, the first stage is not: the hardest second counts, also when it was the first, and all have to be in a row
    for (const bool first : {false, true}) {
        Game menu{.a_point = first ? 0.0008 : 0.0003};
        menu.fineness.new_card(true);
        menu.play(12, 4);
        menu.a_point = first ? 0.0003 : 0.0008;
        menu.play(15, 4);
        CHECK(menu.scale == 3 && menu.changes == 2);
    }
    Game pause{.a_point = 0.0003}; // two seconds that are too much even now: from the beginning again
    pause.fineness.new_card(true);
    pause.play(15, 4);
    pause.rest = 0.013;
    pause.play(2, 4);
    pause.rest = 0;
    pause.play(15, 4);
    CHECK(pause.scale == 1);
    pause.play(15, 4);
    CHECK(pause.scale == 4);
    Game hard{.a_point = 0.0003};
    hard.fineness.new_card(true);
    for (int stage = 0; stage < 20; stage++) {
        hard.a_point = 0.0003;
        hard.play(18, 4);
        hard.a_point = 0.0030;
        hard.play(2, 4);
    }
    CHECK(hard.scale == 1 && hard.changes == 1);

    // The chip would have the time, but the PC as a whole is late as soon as the picture is finer: both share the power of a thin laptop
    Game thin{.a_point = 0.0005};
    thin.fineness.new_card(true);
    thin.late_from = 2, thin.one_late_in = 3;
    thin.play(27, 3);
    CHECK(thin.scale == 3);
    thin.play(8, 3);
    CHECK(thin.scale == 1 && thin.changes == 4);
    thin.play(590, 3);
    CHECK(thin.scale == 1 && thin.changes == 4);
    thin.play(3 * 3600, 3); // it tries again after 10 and 40 minutes, for some seconds
    CHECK(thin.scale == 1 && thin.changes == 10);
    Game other{.a_point = 0.0005}; // another program was busy for a while
    other.fineness.new_card(true);
    other.play(30, 3);
    CHECK(other.scale == 3);
    other.late_from = 1, other.one_late_in = 3;
    other.play(10, 3);
    CHECK(other.scale < 3);
    other.one_late_in = 0;
    other.play(20 * 60, 3);
    CHECK(other.scale == 3);
    Game busy{.a_point = 0.0005}; // late from the beginning: no finer picture on top of it
    busy.fineness.new_card(true);
    busy.late_from = 1, busy.one_late_in = 20;
    busy.play(60, 3);
    CHECK(busy.scale == 1 && busy.changes == 1);
    busy.one_late_in = 0; // the stage is over
    busy.play(30, 3);
    CHECK(busy.scale == 3);
    Game load{.a_point = 0.0005}; // now and then a late field while a stage is read
    load.fineness.new_card(true);
    load.play(30, 3);
    CHECK(load.scale == 3);
    load.late_from = 1, load.one_late_in = 10;
    load.play(600, 3);
    CHECK(load.scale == 3);
    Game strong_card{.a_point = 0.0002}; // a slow processor beside a card of its own: a coarser picture would not help
    strong_card.fineness.new_card(false);
    strong_card.late_from = 1, strong_card.one_late_in = 2;
    strong_card.play(60, 6);
    CHECK(strong_card.scale == 6 && strong_card.changes == 1);

    Game unseen{.a_point = 0.0005}; // for a minute no picture is shown, and only then a coarser one can come: it counts as late once and not twenty times
    unseen.fineness.new_card(true);
    unseen.play(30, 2);
    CHECK(unseen.scale == 2);
    for (int field = 0; field < 3600; field++)
        unseen.fineness.field({0.002, 2, 2, 200, field % 3 == 0});
    CHECK(unseen.fineness.most() == 1);
    unseen.play(330, 2);
    CHECK(unseen.scale == 2);
    ae3::Fineness heavy; // nor is what was too much for the card forgotten when the last pictures of that size are easy to draw
    heavy.new_card(false);
    for (int field = 0; field < 120; field++)
        heavy.field({0.030, 4, 4, 200, false});
    CHECK(heavy.most() == 2);
    for (int field = 0; field < 600; field++)
        heavy.field({0.014, 4, 4, 200, false});
    CHECK(heavy.most() == 2);

    Game window{.a_point = 0.0005}; // the window becomes larger
    window.fineness.new_card(true);
    window.play(30, 2);
    CHECK(window.scale == 2);
    window.play(30, 4);
    CHECK(window.scale == 4);
    ae3::Fineness silent; // a card that says nothing about its time gets what the window needs
    silent.new_card(false);
    for (int i = 0; i < 10000; i++)
        silent.field({-1, 4, 4});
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
