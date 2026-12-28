#include "frame_rate.h"

#include "jumps.h"
#include "loops.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ae3::frame_rate {
namespace {

// One game per process, on the game thread, like the other Jumps entry points.
Jumps *jumps = nullptr;

// The port watches the outside of each chain, including any mods. A diagnostic --watch
// on one of these functions must still go through the same code.
std::map<Address, Entry> timing;
std::optional<EuropeanTime> european_time;
struct {
    bool woven = false;
    // Is it the second half? In the step that is calculated now, in the one before, whose list draws its picture, and in the one before that: the same list has put
    // its picture on the screen.
    bool second[3]{};
} film;
Address screen_options, tv_system, picture_rate, picture_time, european_language, stage_frames;

// These functions have no arguments on the stack. A nested call leaves the result for the
// game's caller, and also lets the original setter reset the correct counter in each release.
bool run_body(GameCall &call)
{
    Registers args;
    std::ranges::copy(call.integers, args.integers);
    std::ranges::copy(call.vectors, args.vectors);
    if (!call_game(jumps->go_on(call.address()), args, *call.game_stack)) {
        call.leave();
        return false;
    }
    call.rax = args.rax;
    call.rdx = args.rdx;
    call.xmm0 = args.xmm0;
    call.xmm1 = args.xmm1;
    return true;
}

void every_picture(GameCall &call)
{
    if (run_body(call))
        film = {.woven = at<PictureOptions>(screen_options)->keep_every_picture(european_time.has_value())};
}

// These calculations have two paths in the same executable. Select the one for 60 steps
// only inside the calculation, leaving the screen, textures, lettering and language alone.
template <class T> void with_value(GameCall &call, Address address, T value)
{
    T &field = *at<T>(address);
    struct Restore {
        T &field;
        T original;
        ~Restore() { field = original; }
    } restore{field, field};
    field = value;
    run_body(call);
}

void count_time(GameCall &call)
{
    // The stage clock counts all steps and divides by pictureRate for the record in hundredths.
    // The save clock counts only PAL fields. Keep the original limits (one hour and 400 hours).
    auto &frames = *at<std::uint32_t>(stage_frames);
    const auto next = std::min(frames + 1, static_cast<std::uint32_t>(EuropeanTime::rate * 3600));
    if (european_time->count_saved_field())
        with_value(call, picture_rate, 50.0f);
    frames = next;
}

} // namespace

bool handle(GameCall &call)
{
    const auto it = timing.find(call.address());
    if (it == timing.end())
        return false;
    it->second(call);
    return true;
}

std::optional<bool> second_half_of_film(bool next)
{
    return film.woven ? std::optional(film.second[next ? 1 : 2]) : std::nullopt;
}

void stop()
{
    for (const auto &[function, entry] : timing)
        jumps->stop_watching(function);
    timing.clear();
    european_time.reset();
    film = {};
    jumps = nullptr;
}

void install(const Places &places, Jumps &table, bool pal)
{
    jumps = &table;
    const auto here = [&places](Address address) {
        const auto place = places.here(address);
        if (!place)
            throw std::runtime_error("The game image is missing a place needed for the frame rate.");
        return place;
    };
    const auto watch = [&](Address address, Entry entry) {
        const auto function = here(address);
        timing.emplace(function, entry);
        jumps->watch(function, [](GameCall &call) {
            crossings = crossings - 1;
            handle(call);
        });
    };
    screen_options = here(0x00649DD0);
    watch(0x00284230, every_picture);
    if (!pal)
        return;
    european_time.emplace();
    tv_system = here(0x00635480);
    picture_rate = here(0x00635484);
    picture_time = here(0x00635488);
    european_language = here(0x006354D0);
    stage_frames = here(0x00647CA8);
    watch(0x00159B68, [](GameCall &call) { // game_setVersion
        if (run_body(call)) {
            *at<float>(picture_rate) = EuropeanTime::rate;
            *at<float>(picture_time) = EuropeanTime::step;
        }
    });
    watch(0x0024B840, [](GameCall &call) { // palFieldsToNtscFields: DemoStream already gets 59.94 Hz fields
        call.rax = call.integers[0];
    });
    watch(0x0031A240, [](GameCall &call) { // Mpeg2Stream_update(movie, time): let 25 Hz pictures follow 48 kHz sound
        const auto field = EuropeanTime::movie_field(static_cast<std::uint32_t>(call.integers[1]));
        film.second[2] = std::exchange(film.second[1], std::exchange(film.second[0], (field & 1) != 0));
        call.integers[1] = field;
        call.next = jumps->go_on(call.address());
    });
    watch(0x004E2730, [](GameCall &call) { // MpegDemoScene_update: the pause before a film of the story is counted in steps of two fields each
        constexpr Address state = 0xF4;
        if (*at<std::int32_t>(static_cast<Address>(call.integers[0]) + state) == 1)
            with_value(call, picture_time, EuropeanTime::step / 2);
        else
            call.next = jumps->go_on(call.address());
    });
    watch(0x003F63B0, [](GameCall &call) { // sg2_setTickRate, for music and sequences
        call.integers[0] = 60;
        call.next = jumps->go_on(call.address());
    });
    // sg2 takes a whole number of ticks per second. Correct the 0.1% difference from
    // 60000/1001 in the percentage-to-step factors for Sg2Sequence open, play, setParam,
    // setSpeed and tempo events. Sample playback and pitch use the unchanged 48 kHz clock.
    for (const Address factor : {0x0072C558, 0x0072C560, 0x0072C568, 0x0072C590, 0x0072C598})
        *at<double>(here(factor)) *= EuropeanTime::sequence_scale;
    watch(0x0051E98C, [](GameCall &call) { // FrameTimes_set: the four 60 Hz limits in bus cycles
        if (run_body(call)) {
            constexpr std::uint32_t times[]{2457060, 2410060, 2660060, 2860060};
            std::memcpy(at(call.integers[0]), times, sizeof times);
        }
    });
    watch(0x0022E20C, count_time); // playTime_countFrame
    watch(0x00530544, [](GameCall &call) { with_value(call, picture_rate, 50.0f); }); // DataSelect_updatePlayInfo
    watch(0x002B392C, [](GameCall &call) { with_value<std::uint8_t>(call, european_language, 0); }); // StageClock_draw: countdown and beeps
    for (const Address function : {
             0x0038FE84, // getFrameScale
             0x001306F0, // FilmList_stepPlayback (studio)
             0x00617AEC, // AkieTagHandler_run: text_wait
             0x00343FB8, // PlayerBody_moveInAir
             0x005980F8, // ClubStandSwing_updateSwing: motion marks
             0x0020CCB0, // Debris_update: bounce
             0x0054F7E4, // MGSPlayerEntity_construct: motion scale
             0x002DC3D4, 0x002DC7F4, 0x002DCCF4 // grenade release, standing and against either wall
         })
        watch(function, [](GameCall &call) { with_value(call, tv_system, 0); });
    // Two things inside them have a place on the screen, and that keeps its 512 lines.
    for (const Address function : {
             0x00116320, // captionKeeper_showFrame, in FilmList_stepPlayback
             0x0054C6B0  // MGSRadarEntity_construct, in MGSPlayerEntity_construct
         })
        watch(function, [](GameCall &call) { with_value(call, tv_system, 1); });
}

} // namespace ae3::frame_rate
