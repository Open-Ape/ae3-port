// The limit for the work of the graphics card, and the choice of how fine the picture is. The processor draws here (WARP), so no card is needed.
#include "check.h"

#include "program/card_load.h"

#include <d3d11_1.h> // brings the d3d11.h of Windows; by its own name the one of the renderer would be found
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <deque>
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
    std::deque<ae3::DrawnField> on_their_way{};
    void play(double seconds, unsigned wanted)
    {
        for (int field = 0; field < static_cast<int>(seconds * 60); field++, fields++) {
            const unsigned next = std::min(wanted, fineness.most());
            changes += next != scale;
            scale = next;
            const bool late = one_late_in && static_cast<int>(scale) >= late_from && field % one_late_in == 0;
            const unsigned draws = film ? fields % 2 * 4 : loads && fields % (60 * loads) < 10 ? 0 : 200;
            on_their_way.push_back({rest + a_point * scale * scale, scale, draws, late});
            if (on_their_way.size() > ae3::CardLoad::most_on_their_way) {
                fineness.done(on_their_way.front());
                on_their_way.pop_front();
            }
            fineness.ends(draws, wanted);
        }
    }
};

// The same without a delay
void tell(ae3::Fineness &fineness, double seconds, unsigned scale, unsigned wanted, unsigned draws, bool late = false)
{
    fineness.done({seconds, scale, draws, late});
    fineness.ends(draws, wanted);
}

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

    Game twice{.a_point = 0.0085 / 9}; // 8.5 ms at three times the resolution are good, but not if there are to be pictures in between: 17 are more than there are
    twice.fineness.new_card(false);
    twice.play(60, 3);
    CHECK(twice.scale == 3);
    twice.fineness.pictures(2);
    twice.play(10, 3);
    CHECK(twice.scale == 2 && twice.changes == 2);
    twice.play(600, 3);
    CHECK(twice.scale == 2 && twice.changes == 2);

    // The 4K test run spent 4.45 ms at 6x. Four such pictures cannot fit in 16.68 ms.
    Game fast_screen{.a_point = 0.00445 / 36};
    fast_screen.fineness.new_card(false);
    fast_screen.fineness.pictures(4);
    fast_screen.play(10, 6);
    CHECK(fast_screen.scale == 5);
    fast_screen.play(60, 6);
    CHECK(fast_screen.scale == 5);
    fast_screen.rest = 0.003; // mostly fixed cost, which persists even at low detail
    fast_screen.play(20, 6);
    CHECK(fast_screen.scale == 4);
    fast_screen.rest = 0.010; // even the two-picture budget is gone
    fast_screen.play(10, 6);
    CHECK(fast_screen.scale < 4);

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
    pause.play(15.5, 4); // the half second behind the start does not count, so the slow ones are whole seconds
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
    Game load{.a_point = 0.0005}; // now and then a late field, and a second full of them while a stage is read
    load.fineness.new_card(true);
    load.play(30, 3);
    CHECK(load.scale == 3);
    load.late_from = 1, load.one_late_in = 60;
    load.play(600, 3);
    CHECK(load.scale == 3);
    for (int stage = 0; stage < 10; stage++) {
        load.one_late_in = 3;
        load.play(1, 3);
        load.one_late_in = 0;
        load.play(9, 3);
    }
    CHECK(load.scale == 3 && load.changes == 2);
    load.one_late_in = 30; // two in each second are too many in the end, but not as soon as four
    load.play(8, 3);
    CHECK(load.scale == 3);
    load.play(2, 3);
    CHECK(load.scale == 2);
    load.one_late_in = 60; // and with that they are forgotten
    load.play(20, 3);
    CHECK(load.scale == 2);
    Game uneven{.a_point = 0.0005}; // the 20 seconds have to be in a row here as well
    uneven.fineness.new_card(true);
    for (int stage = 0; stage < 20; stage++) {
        uneven.late_from = 1, uneven.one_late_in = 0;
        uneven.play(12, 3);
        uneven.one_late_in = 20;
        uneven.play(1, 3);
    }
    CHECK(uneven.scale == 1);
    Game slowed{.a_point = 0.0005}; // a driver that holds the finer pictures back shows that in a film as well
    slowed.fineness.new_card(true);
    slowed.play(30, 3);
    CHECK(slowed.scale == 3);
    slowed.film = true, slowed.late_from = 2, slowed.one_late_in = 20;
    slowed.play(12, 3);
    CHECK(slowed.scale == 1);
    for (const int one_in : {400, 60}) { // a screen with 59.79 refreshes a second leaves out one picture in 400. One in each second is more than that
        Game screen{.a_point = 0.0005};
        screen.fineness.new_card(true);
        screen.late_from = 1, screen.one_late_in = one_in;
        screen.play(40, 3);
        CHECK(screen.scale == (one_in == 400 ? 3u : 1u));
    }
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
        tell(unseen.fineness, 0.002, 2, 2, 200, field % 3 == 0);
    CHECK(unseen.fineness.most() == 1);
    unseen.play(330, 2);
    CHECK(unseen.scale == 2);
    ae3::Fineness heavy; // nor is what was too much for the card forgotten when the last pictures of that size are easy to draw
    heavy.new_card(false);
    for (int field = 0; field < 120; field++)
        tell(heavy, 0.030, 4, 4, 200);
    CHECK(heavy.most() == 2);
    for (int field = 0; field < 600; field++)
        tell(heavy, 0.014, 4, 4, 200);
    CHECK(heavy.most() == 2);

    // A scene ends in the middle of a second. What is known of this one counts too: the time of the card, and pictures that were late
    const auto ends = [](int fields, double seconds, int one_late_in, int quiet) {
        ae3::Fineness f;
        f.new_card(true);
        for (int field = 0; field < 30 + 20 * 60; field++)
            tell(f, 0.0005, 1, 3, 200);
        for (int field = 0; field < fields; field++)
            tell(f, seconds, 1, 3, 200, one_late_in && field % one_late_in == 0);
        for (int field = 0; field < quiet; field++)
            tell(f, 0, 1, 3, 0);
        return f.most();
    };
    for (const int quiet : {5, 100}) { // at once, and when the next second has begun
        CHECK(ends(0, 0, 0, quiet) == 3 && ends(55, 0.0005, 0, quiet) == 3);
        CHECK(ends(40, 0.0030, 0, quiet) == 1 && ends(40, 0.0020, 0, quiet) == 2); // 12 and 8 ms at twice the resolution
        CHECK(ends(40, 0.0005, 12, quiet) == 1 && ends(55, 0.0005, 14, quiet) == 1);
        CHECK(ends(40, 0.0005, 40, quiet) == 3); // a single one
    }
    ae3::Fineness hidden; // nobody sees the picture of a minimized window: it stays as it is, and what the card says about it does not count
    hidden.new_card(true);
    for (int field = 0; field < 30 + 20 * 60; field++)
        tell(hidden, 0.0005, 1, 3, 200);
    for (int field = 0; field < 100; field++)
        hidden.done({0.030, 1, 0, true, false}), hidden.ends(0, 3, false);
    CHECK(hidden.most() == 1);
    tell(hidden, 0.0005, 1, 3, 0);
    CHECK(hidden.most() == 3);
    ae3::Fineness pieces; // half a second of a scene, half a second of a film: that proves nothing
    pieces.new_card(true);
    for (int field = 0; field < 100 * 60; field++)
        tell(pieces, 0.0005, 1, 3, field % 60 < 30 ? 200u : field % 60 < 50 ? 4u : 0u);
    CHECK(pieces.most() == 1);
    ae3::Fineness uneasy; // every other second is too much: that is not three in a row
    uneasy.new_card(false);
    for (int field = 0; field < 100 * 60; field++)
        tell(uneasy, (field + 30) / 60 % 2 ? 0.013 : 0.005, 3, 3, 200); // the first half second does not count
    CHECK(uneasy.most() >= 3);
    // Late pictures, and one second in which the card was busy with something else as well: it may try again later. Three such seconds in a row are too much for it
    for (const bool always : {false, true}) {
        ae3::Fineness f;
        f.new_card(true);
        for (int field = 0; field < 30 + 20 * 60 + 5; field++)
            tell(f, 0.0005, 1, 2, field < 30 + 20 * 60 ? 200u : 0u);
        CHECK(f.most() == 2);
        for (int field = 0; field < 30 + 3 * 60; field++)
            tell(f, field >= 30 + 2 * 60 || always ? 0.013 : 0.002, 2, 2, 200, field >= 30 && field % 15 == 0);
        CHECK(f.most() == 1);
        for (int field = 0; field < 600 * 60 + 10; field++)
            tell(f, 0.0005, 1, 2, field < 600 * 60 ? 200u : 0u);
        CHECK(f.most() == (always ? 1u : 2u));
    }

    Game window{.a_point = 0.0005}; // the window becomes larger
    window.fineness.new_card(true);
    window.play(30, 2);
    CHECK(window.scale == 2);
    window.play(30, 4);
    CHECK(window.scale == 4);
    ae3::Fineness silent; // a card that says nothing about its time gets what the window needs
    silent.new_card(false);
    for (int i = 0; i < 10000; i++)
        tell(silent, -1, 4, 4, 200);
    CHECK(silent.most() >= 4);
}

// The game reads a picture back and works on its next list, and the card has nothing to do until that comes: this time is not the card's.
void rest()
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)));
    D3D11_TEXTURE2D_DESC form{8, 8, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D> picture, copy;
    CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &picture)));
    form.Usage = D3D11_USAGE_STAGING, form.BindFlags = 0, form.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(device->CreateTexture2D(&form, nullptr, &copy)));
    ae3::CardLoad load;
    double said = 0;
    unsigned answers = 0;
    constexpr DWORD pause = 12; // ms
    for (unsigned field = 0; field < 30; field++) {
        load.work_begins(device.Get());
        context->CopyResource(copy.Get(), picture.Get());
        D3D11_MAPPED_SUBRESOURCE bytes{};
        CHECK(SUCCEEDED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &bytes))); // waits, so the card has had all until here
        context->Unmap(copy.Get(), 0);
        load.work_ends();
        load.no_more_work();
        Sleep(pause);
        load.work_begins(device.Get());
        if (const double seconds = load.field_ends(device.Get()).seconds; seconds >= 0)
            said += seconds, answers++;
    }
    CHECK(answers == 30 - ae3::CardLoad::most_on_their_way);
    std::printf("a copy of 8 x 8 points and %lu ms without work: the card has worked for %.3f ms, as it says\n", pause, said / answers * 1000);
    CHECK(said / answers * 1000 < pause / 2);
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
        const auto [seconds, scale, draws, late, seen] = load.field_ends(device.Get(), {.scale = field + 1, .draws = field + 2, .late = field % 3 == 0, .seen = field % 5 != 0});
        load.work_ends();
        CHECK(field < ae3::CardLoad::most_on_their_way ? seconds < 0 : seconds > 0);
        if (field >= ae3::CardLoad::most_on_their_way) { // and it is about this one, with what was said of it then
            const unsigned earlier = field - ae3::CardLoad::most_on_their_way;
            CHECK(scale == earlier + 1 && draws == earlier + 2 && late == (earlier % 3 == 0) && seen == (earlier % 5 != 0));
        }
        said += std::max(0.0, seconds);
        BOOL done = FALSE;
        if (field >= ae3::CardLoad::most_on_their_way)
            CHECK(context->GetData(ends[field - ae3::CardLoad::most_on_their_way].Get(), &done, sizeof done, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK);
    }
    const double took = now() - began;
    std::printf("%u fields in %.0f ms, of them %.0f in which the card has worked, as it says\n", fields, took * 1000, said * 1000);
    CHECK(said > took * 0.8 && said < took * 1.05); // all three pieces count
    load.forget();
    CHECK(load.field_ends(device.Get()).seconds < 0); // begins again
}

// The card cannot always tell the time of a field. The player has missed that field all the same. A card that has not answered yet says nothing.
void without_a_time()
{
    for (const int late : {0, 1, 2}) { // so many near the end, the last of them without a time
        ae3::Fineness f;
        f.new_card(true);
        std::deque<ae3::DrawnField> on_their_way;
        const auto field = [&](double seconds, unsigned draws, bool is_late) {
            on_their_way.push_back({seconds, 1, draws, is_late});
            if (on_their_way.size() > ae3::CardLoad::most_on_their_way)
                f.done(on_their_way.front()), on_their_way.pop_front();
            f.ends(draws, 3);
        };
        for (int i = 0; i < 30 + 20 * 60; i++) {
            if (i == 600)
                f.done({});
            field(0.0005, 200, false);
        }
        field(0.0005, 200, late == 2);
        field(late ? -1 : 0.0005, 200, late > 0);
        for (int i = 0; i < 5; i++)
            field(0.0001, 0, false);
        CHECK(f.most() == (late == 2 ? 1U : 3U));
    }
    for (const int untold : {0, 1, 2}) { // of the last two, both late, so many without a time. Then the game loads for longer than a second
        ae3::Fineness f;
        f.new_card(true);
        for (int i = 0; i < 30 + 20 * 60; i++)
            f.done({0.0005, 1, 200, false}), f.ends(200, 3);
        for (int i = 0; i < 2; i++)
            f.done({i < untold ? -1 : 0.0005, 1, 200, true}), f.ends(200, 3);
        for (int i = 0; i < 100; i++)
            f.done({0.0001, 1, 0, false}), f.ends(0, 3);
        CHECK(f.most() == 1);
    }
}

// A European game has 20 ms for a field and 50 fields in a second: what is too much for an American one can be in time there.
void european()
{
    constexpr double field = 1.0 / 50;
    const auto after = [](ae3::Fineness f, double seconds, int fields) {
        f.new_card(false);
        for (int i = 0; i < fields; i++)
            tell(f, seconds, 3, 3, 200);
        return f.most();
    };
    CHECK(after(ae3::Fineness(), 0.013, 600) < 3 && after(ae3::Fineness(field), 0.013, 600) >= 3 && after(ae3::Fineness(field), 0.0145, 600) < 3);
    // An integrated card has to show for 20 seconds that it can do more. The first half second after a change does not count.
    for (const bool pal : {false, true}) {
        const int second = pal ? 50 : 60;
        for (const int missing : {1, 0}) { // fields. The five empty ones at the end count as well
            ae3::Fineness f = pal ? ae3::Fineness(field) : ae3::Fineness();
            f.new_card(true);
            for (int i = 0; i < 30 + 20 * second - 5 - missing; i++)
                tell(f, 0.0005, 1, 3, 200);
            for (int i = 0; i < 5; i++)
                tell(f, 0, 1, 3, 0);
            CHECK(f.most() == (missing ? 1u : 3u));
        }
    }
}

} // namespace

int main()
{
    choice();
    european();
    without_a_time();
    rest();
    limit();
    std::puts("card: good");
}
