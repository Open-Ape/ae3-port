// ae3-port.exe: starts the game.
#include "again.h"
#include "before_the_game.h"
#include "clock.h"
#include "coverage.h"
#include "ending.h"
#include "distance.h"
#include "faults.h"
#include "first_start.h"
#include "frame_rate.h"
#include "hardware.h"
#include "image.h"
#include "jumps.h"
#include "kernel.h"
#include "kernel_calls.h"
#include "log.h"
#include "loops.h"
#include "memory.h"
#include "menu_session.h"
#include "mods/values.h"
#include "oddities.h" // common/
#include "options.h"
#include "patches.h"
#include "pictures.h"
#include "player.h"
#include "question.h"
#include "profile.h"
#include "restart.h"
#include "screen.h"
#include "sif.h"
#include "sound_file.h"
#include "speed.h"
#include "stage_entry.h"
#include "version.h"
#include "watching.h"
#include "which_disc.h"

#include "platform/pads.h"
#include "platform/speaker.h"
#include "processor.h" // services/
#include "replacements.h" // renderer/

#include <windows.h>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

using namespace ae3;

namespace {

Options options;
Ending ending;
std::optional<Start> game; // the fault handler also needs the running game
std::optional<Jumps> jumps; // of its map

// The logo of the Japanese title. The American game still has the steps in which it swings from side to side, but goes past them, and it begins 20 fields
// later. So before each step of the logo (Title_runLogo of the decompilation) the counter starts at 20, and the end of the bounce leads to the first swing.
// The bounce is the only step that comes to rest with a time that has not run down, and that time is the one for the swing.
Address logo_step = 0x002330FC;
Address logo_elapsed = 0x0073B840, logo_phase = 0x0073B844, logo_remaining = 0x0073B85C;

void move_logo(GameCall &call)
{
    constexpr std::uint8_t swing = 10, rest = 99;
    crossings = crossings - 1; // nothing has left the game
    if (auto &elapsed = *at<std::int32_t>(logo_elapsed); elapsed == 0)
        elapsed = 20;
    if (auto &phase = *at(logo_phase); phase == rest && *at<std::int32_t>(logo_remaining) > 0)
        phase = swing;
    call.next = jumps->go_on(call.address());
}

// Pictures of mods in place of the game's textures, and --textures-out. Null: neither, and nobody looks for any.
std::shared_ptr<renderer::Replacements> pictures_of_mods()
{
    renderer::Replacements::Options wanted;
    for (const mods::Mod &mod : game->list_of_mods.on)
        if (mod.has_textures)
            wanted.folders.push_back(mod.folder / "textures");
    wanted.out = options.textures_out;
    wanted.area = watching::area;
    return wanted.folders.empty() && wanted.out.empty() ? nullptr : std::make_shared<renderer::Replacements>(std::move(wanted));
}

void tell_about_pictures(const renderer::Replacements &replacements)
{
    const auto reports = replacements.report(); // one for each folder
    auto report = reports.begin();
    for (const mods::Mod &mod : game->list_of_mods.on)
        if (mod.has_textures && report != reports.end())
            for (const std::string &line : *report++)
                tell("Mod %s: %s", mod.id.c_str(), line.c_str());
    for (const std::string &line : replacements.written())
        tell("Textures: %s", line.c_str());
}

int play(std::shared_ptr<void> &again)
{
    game.emplace(options, questions, ending);
    if (!game->prepare())
        return 0;
    const Release &release = *release_of(options.program);
    auto &map = game->map;
    auto &world = *game->outside;
    auto &list_of_mods = game->list_of_mods;
    auto &code_of_mods = game->code_of_mods;
    tell("The game image has %zu functions, arithmetic %s, calls by %s", map.functions.size(), map.arithmetic.c_str(), map.link.c_str());
    if (!options.patches.empty())
        patch(map, options.patches);
    ending.with_mods([&] { mods::write_values(list_of_mods, map); });
    clear_code(map);
    jumps.emplace(map, closed_for_mods());
    if (options.program == american && options.settings.title == "jp" && map.find(logo_step))
        jumps->watch(logo_step, move_logo);
    watching::install(*jumps, options, release.pal);
    if (code_of_mods)
        ending.with_mods([&] { code_of_mods->connect(*jumps); });
    kernel.install(map);
    hardware.install();
    services::Timing times;
    times.picture = PictureClock::field_start(1) / Clock::per_second_processor_cycle;
    if (options.settings.quick_station) tell("%s", station_notice);
    if (options.settings.quick_transitions) tell("%s", transition_notice);
    if (options.settings.quick_station || options.settings.quick_transitions) {
        times.quick_file = [](std::string_view name) {
            return quick_read(name, options.settings.quick_station, options.settings.quick_transitions);
        };
    }
    services::Processor second_processor(world, times);
    sif.connect(second_processor);
    if (!options.coverage.empty())
        watch_first_calls(map, *jumps, options.coverage);
    jumps->write_all();
    watch_faults(map);
    on_fault([](const Fault &fault) { ending.fault(fault, game->list_of_mods, game->code_of_mods ? &*game->code_of_mods : nullptr); });
    if (!options.strict())
        oddities.go_on([](const std::string &line) { tell("Goes on after this: %s", line.c_str()); }, place_in_game);
    kernel.on_step([](const Kernel::Step &step) { tell("%s", step.done); });

    // Sound and controllers first, the window last: when the game ends, the window goes first and the sound fades away.
    constexpr EXECUTION_STATE stay_awake = ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED;
    std::optional<platform::Speaker> speaker;
    auto player = options.settings; // the menu can change these, never the choices made for the running game
    std::optional<platform::Pads> pads;
    std::function<Menu::Input()> menu_input;
    if (!options.menu_test.empty() && !started_again()) // the script has already made its choices
        menu_input = menu_script(options.menu_test);
    if (options.plays()) {
        speaker.emplace(options.settings.volume / 100.0, options.settings.mute, platform::make_windows_sound, PictureClock::seconds_of_a_field());
        pads.emplace(platform::Pads::Options{.focused = {}, .key_down = {}, .settings = &player});
        menu_input = [&pads] { return Menu::Input{.devices = pads->devices()}; };
        world.use(*pads);
        SetThreadExecutionState(stay_awake); // a controller does not keep Windows from switching the screen off
    }
    std::optional<SoundFile> sound;
    if (!options.sound.empty())
        sound.emplace(options.sound.string());
    if (sound || speaker)
        sif.on_sound([&](const std::vector<std::int16_t> &samples) {
            if (sound)
                sound->add(samples);
            if (speaker && world.way_to_player() == 1)
                speaker->push(samples);
        });
    std::shared_ptr<renderer::Replacements> replacements;
    ending.with_mods([&] { replacements = pictures_of_mods(); });
    std::optional<Pictures> pictures;
    std::optional<Screen> screen;
    Distance without_window;
    const auto distance = [&](std::uint64_t field, bool wanted) { return world.farther(field, wanted); };
    if (options.draw == "slow")
        pictures.emplace(options.pictures.empty() ? "pictures" : options.pictures, options.every);
    else if (options.draw != "none")
        screen.emplace(Screen::Options{.hidden = options.draw == "hidden", .kei_jacket = options.settings.kei_jacket && release.program != japanese,
                                       .see_farther = distance(0, player.see_farther), .recorded_distance = distance,
                                       .drew_farther = [&](std::uint64_t f, bool on) { world.drew_farther(f, on); }, .pal = release.pal,
                                       .screen_size = map.places.here(0x00649DC8),
                                       .pictures = options.pictures, .every = options.every, .from = options.pictures_from,
                                       .scale = options.draw == "hidden" && !options.settings.scale ? 3 : options.settings.scale,
                                       .look = {options.settings.brightness, options.settings.contrast, options.settings.colour,
                                                renderer::television_look(options.settings.television)},
                                       .slanted = options.settings.slanted,
                                       .width = options.settings.width, .height = options.settings.height, .card = options.settings.card, .lose_card_at = options.lose_card,
                                       .full_screen = options.settings.full_screen, .show_speed = options.settings.show_speed,
                                       .marks = options.session,
                                       .menu_input = std::move(menu_input),
                                       .menu_pause = [&speaker, &pads, &player](bool paused) {
                                           if (!speaker || !pads) // nobody plays
                                               return;
                                           speaker->set_volume(player.volume / 100.);
                                           speaker->set_mute(paused || player.mute);
                                           for (unsigned port = 0; paused && port < 2; port++)
                                               pads->rumble(port, false, 0); // the game would stop it, if it still ran
                                           SetThreadExecutionState(paused ? ES_CONTINUOUS : stay_awake); // the player may have left for the night
                                       },
                                       .sound_speed = [&speaker, &player](unsigned percent) {
                                           if (speaker) {
                                               speaker->set_speed(percent);
                                               speaker->set_mute(player.mute || (percent != 100 && !player.speed_sound));
                                           }
                                       },
                                       .player = &player, .menu_file = pads ? options.settings_file : std::filesystem::path{}, .version = version,
                                       .mods = &list_of_mods, .mod_folders = &options.mods, .at_title = watching::at_title,
                                       .way_to_player = game->going_on ? std::function<double()>([&] { return world.way_to_player(); }) : nullptr,
                                       .pressed = [&pads] { return pads && (pads->read(0).buttons || pads->read(1).buttons); },
                                       .replacements = replacements, .jumps = &*jumps,
                                       .second_half_of_film = frame_rate::second_half_of_film});
    if (!screen) {
        // The software renderer and a run without a display follow the
        // recording too. Neither turns the option on for an ordinary test.
        const auto follow = [&] {
            const auto field = hardware.fields();
            const bool on = distance(field, false);
            if (!on) without_window.stop();
            else if (!without_window.active()) without_window.start(*jumps);
            world.drew_farther(field, without_window.active());
        };
        follow();
        hardware.on_field([&, follow] {
            if (pictures) pictures->field();
            follow();
        });
    }
    ending.window = screen ? &*screen : nullptr;
    speed.into_log(options.plays());
    watch_loops();
    if (options.fields)
        hardware.stop_at_field(options.fields);
    if (options.seconds > 0)
        ending.stop_after(options.seconds);
    std::optional<Watchdog> watchdog;
    if (options.plays()) {
        game->regional_disc->wait_until_it_is_back([] { return ending.window->closed(); });
        watchdog.emplace([] { return ending.patience(); }, [](const std::string &sentence) {
            speed.stopped();
            ending.window->closed() ? tell("%s", sentence.c_str()) : ending.tell_the_end(sentence);
        });
    }
    std::optional<Profile> profile, profile_of_drawing;
    if (!options.profile.empty()) {
        profile.emplace(options.profile, map, options.profile_from);
        auto second = options.profile;
        if (screen)
            screen->on_drawing_thread([&] { profile_of_drawing.emplace(second.replace_filename("drawing-" + second.filename().string()), map, options.profile_from); });
    }
    ending.game_runs = true;
    const bool ended = kernel.run(watching::start_up(), watching::stack_size);
    profile.reset();
    profile_of_drawing.reset();
    watchdog.reset();
    stop_watching_loops();
    if (screen)
        screen->stop_observing();
    if (!screen) {
        hardware.on_field({});
        without_window.stop();
    }
    ending.report(map, speaker ? &*speaker : nullptr, pads ? &*pads : nullptr);
    ending.window = nullptr;
    if (screen && screen->start_again()) again = screen->keep_window();
    screen.reset();
    if (replacements) {
        replacements->finish(); // writes the textures that still wait for it
        tell_about_pictures(*replacements);
    }
    return ending.finish(ended);
}

} // namespace

int main()
{
    std::setlocale(LC_CTYPE, ".UTF-8"); // for std::filesystem: folders can have names with letters that the language of this Windows does not have
    const auto tell_the_end = [](const std::string &sentence) { ending.tell_the_end(sentence); };
    no_silent_end(tell_the_end);
    on_no_space([](const std::string &sentence) {
        if (somebody_plays())
            questions.tell(sentence);
    });
    claim_address_space();
    try {
        if (only_answers())
            return 0;
        options = read_options();
        ending.options = &options;
        if (!options.check_mods.empty())
            return check_mods(options);
        if (!have_disc(options))
            return 0;
        std::shared_ptr<void> again;
        const int result = play(again);
        game.reset(); // the next start needs the memory cards
        if (result || !again)
            return result;
        ending.game_runs = false;
        return start_again(std::move(again), options.log);
    } catch (const std::exception &problem) {
        if (!ending.because_of_mods && !ending.game_runs) // a file, a folder or the graphics card is missing. Nobody has to be asked about the mods next time
            ending.start_file.ended();
        if (game) game->give_back_cards();
        tell_the_end(problem.what());
        return 1;
    }
}
