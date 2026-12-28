// ae3-port.exe: starts the game.
#include "again.h"
#include "call.h"
#include "clock.h"
#include "coverage.h"
#include "disc_image.h"
#include "faults.h"
#include "first_start.h"
#include "graphics.h"
#include "hardware.h"
#include "image.h"
#include "kernel.h"
#include "kernel_calls.h"
#include "log.h"
#include "loops.h"
#include "memory.h"
#include "oddities.h" // common/
#include "options.h"
#include "patches.h"
#include "pictures.h"
#include "player.h"
#include "profile.h"
#include "regional_disc.h"
#include "screen.h"
#include "sif.h"
#include "sound_file.h"
#include "speed.h"
#include "stage_entry.h"
#include "version.h"
#include "waiting.h"
#include "which_disc.h"
#include "world.h"

#include "platform/pads.h"
#include "platform/speaker.h"
#include "processor.h" // services/

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>

using namespace ae3;

namespace {

GameMap map;

// Places in the game, by their American addresses. find_places() puts those of the release that runs in their place.
//
// What the start-up code of the original (src/asm/crt0.S in the decompilation) does before main() and after it. The registers and
// the memory that it clears are clear already.
Address fill_stack = 0x001036D8, set_up_heap = 0x00435AB0, prepare_library = 0x0043FE58, register_exceptions = 0x001000A0, call_constructors = 0x00428AB8,
        call_at_exit = 0x00428B80, call_destructors = 0x00100000, destroy = 0x00628234, game_main = 0x001037E8, leave_program = 0x00428CB8;
Address arguments = 0x0072D6C0, heap = 0x00772910;
constexpr std::uint32_t heap_size = 0x10000, stack_size = 0x60000;

std::vector<Kernel::Step> start_up()
{
    // The kernel leaves the arguments of the program there: their number, up to 16 addresses, the text.
    const std::string name = "cdrom0:\\" + map.places.release + ";1";
    const Address text = arguments + 4 + 16 * 4;
    *at<std::uint32_t>(arguments) = 1;
    *at<std::uint32_t>(arguments + 4) = text;
    std::memcpy(at(text), name.c_str(), name.size() + 1);
    return {
        {fill_stack, {}, "The stack of the original is filled with its pattern"},
        {set_up_heap, {heap, heap_size}, "The heap of the C library is set up"},
        {prepare_library, {}, "Sony's kernel library is ready"},
        {register_exceptions, {}, "Tables for exceptions are registered"},
        {call_constructors, {}, "All constructors have run"},
        {call_at_exit, {destroy}, "main starts"},
        {game_main, {1, arguments + 4}, "main has returned"},
        {leave_program, {}, "The program has ended", true},
    };
}

// The stage constructor sets up the display mode. A long first
// load can then make 0051E198 run two updates per picture for 50 updates.
Address stage_setup = 0x0022D7B4, display = 0x0051E198;
Address active_display = 0x00649DC0; // the object that `display` gets
std::optional<StageEntry> stage_entry;

// Watch the game's display calls separately from host presentation. The hardware
// can present the same picture for several fields while a room is loading.
std::uint64_t room_until = 0, last_display = 0;

void check_intro(const GameCall &call)
{
    if (call.address() == display && hardware.fields() < room_until) {
        const auto field = hardware.fields();
        if (last_display && field > last_display + 2)
            tell("Room load: %llu fields between display calls, ending at field %llu", field - last_display, field);
        last_display = field;
    }
    if (!stage_entry)
        return;
    if (call.address() == stage_setup)
        stage_entry->begin();
    if (call.address() != display || !stage_entry->display(console_time.now()))
        return;
    // The game's own one-shot timing reset (0028419C). Verify the active
    // display object passed by 00283F08 before touching it. The Japanese one is 16 bytes shorter: it has its timing as constants.
    const Address reset = map.places.release == japanese ? 0x368 : 0x378;
    const Address object = *at<Address>(active_display);
    if (object == call.integers[0] && ram.contains(object) && object < ram.end - reset) {
        *at(object + reset) = 1;
        tell("Reset the picture timing after loading the stage");
    }
}

void intro_call(GameCall &call)
{
    crossings = crossings - 1; // nothing has left the game
    check_intro(call);
    call.next = map.find(call.address())->at;
}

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
    call.next = map.find(call.address())->at;
}

// For looking for mistakes: the calls of some functions with their first arguments, and who called.
void log_call(GameCall &call)
{
    check_intro(call); // an explicit --watch replaces the usual handler
    const Function *f = map.find(call.address());
    tell("%s(%X, %X, %X, %X) from %s", f->name.c_str(), static_cast<unsigned>(call.integers[0]), static_cast<unsigned>(call.integers[1]),
         static_cast<unsigned>(call.integers[2]), static_cast<unsigned>(call.integers[3]), map.describe(static_cast<Address>(call.return_address)).c_str());
    call.next = f->at;
}

// Steps of the game that are worth a line in the log. The functions are watched; nothing changes for the game.
struct Note {
    Address function;
    const char *text;
    std::size_t argument; // the text that it gets
};
Note notes[] = {
    {0x0049B0F0, "Loads the module", 0},
    {0x001DBB00, "Opens the file", 2},
};
// The game never ends itself while all is well (Kernel::end). These come first: before the destructors of the whole program run, and say who wanted it.
Address abort_program = 0x00428B28;

void log_note(GameCall &call)
{
    for (const Note &note : notes)
        if (note.function == call.address()) {
            const auto *name = at<const char>(call.integers[note.argument] & 0xFFFFFFFF);
            tell("%s %s", note.text, name);
            if (std::string_view(name).ends_with("/actionseq.asq")) {
                const auto field = hardware.fields();
                if (field >= room_until) last_display = 0;
                room_until = field + PictureClock::fields_in_a_minute() / 12; // five seconds
            }
        }
    if (call.address() == leave_program || call.address() == abort_program)
        tell("The game calls %s. Functions on the stack, the last call first:\n%s", call.address() == abort_program ? "abort" : ("exit with " + std::to_string(static_cast<int>(call.integers[0]))).c_str(),
             functions_on_stack(call).c_str());
    call.next = map.find(call.address())->at;
}

// --watch all: the last calls of all functions, for a report. It shows who was at work when a function has destroyed the stack.
struct LastCall {
    Address function, from;
    std::uint32_t arguments[4];
    std::uint64_t stack;
};
constexpr std::size_t last_calls_kept = 60;
std::vector<LastCall> last_calls;
std::uint64_t calls_seen;

void remember_call(GameCall &call)
{
    crossings = crossings - 1; // nothing has left the game
    LastCall &last = last_calls[calls_seen++ % last_calls_kept];
    last = {call.address(), static_cast<Address>(call.return_address), {}, reinterpret_cast<std::uint64_t>(&call.return_address)};
    for (std::size_t i = 0; i < 4; i++)
        last.arguments[i] = static_cast<std::uint32_t>(call.integers[i]);
    call.next = map.find(call.address())->at;
}

void tell_last_calls()
{
    for (std::uint64_t i = calls_seen > last_calls_kept ? calls_seen - last_calls_kept : 0; i < calls_seen; i++) {
        const LastCall &c = last_calls[i % last_calls_kept];
        tell("sp %08llX  %s(%X, %X, %X, %X) from %s", static_cast<unsigned long long>(c.stack), map.describe_start(c.function).c_str(), c.arguments[0], c.arguments[1],
             c.arguments[2], c.arguments[3], map.describe(c.from).c_str());
    }
}

Address in_a_loop_that_waits = 0x004388F8; // sceSifGetSreg: such a loop is only recognised if it stays in the game

void find_places()
{
    const auto here = [](Address american) {
        const Address place = map.places.here(american);
        if (!place) {
            char number[12];
            std::snprintf(number, sizeof number, "%08X", american);
            throw std::runtime_error("The game image for " + map.places.release + " does not say where " + number + " is. It does not belong to this program.");
        }
        return place;
    };
    for (Address *const place : {&fill_stack, &set_up_heap, &prepare_library, &register_exceptions, &call_constructors, &call_at_exit, &call_destructors, &destroy, &game_main,
                                 &leave_program, &arguments, &heap, &stage_setup, &display, &active_display, &abort_program, &in_a_loop_that_waits})
        *place = here(*place);
    for (Note &note : notes)
        note.function = here(note.function);
}

void watch_all()
{
    last_calls.resize(last_calls_kept);
    for (const Function &f : map.functions)
        if (f.address != in_a_loop_that_waits && *at(f.address) == 0xE9) // a plain jump: nobody else watches it
            write_watch(f.address, remember_call);
}

void watch_calls(const std::string &addresses)
{
    if (addresses == "all")
        return watch_all();
    for (std::size_t i = 0; i < addresses.size(); i += 9) {
        const auto address = static_cast<Address>(std::stoul(addresses.substr(i, 8), nullptr, 16));
        if (!map.find(address))
            throw std::runtime_error("There is no function at " + addresses.substr(i, 8) + ".");
        write_watch(address, log_call);
    }
}

std::atomic<bool> failed, closing; // closing: the player has closed the window
std::atomic<bool> game_runs;
std::string reason;                // of the end, as one sentence
Options options;
bool have_options;

// What ends the program although nobody has asked for it: one sentence in the log, and for a player the same in a window.
void tell_the_end(const std::string &sentence)
{
    tell("%s", sentence.c_str());
    std::fprintf(stderr, "%s\n", sentence.c_str());
    std::fflush(stderr);
    if (!(have_options ? options.plays() : somebody_plays()))
        return;
    std::string text = sentence;
    if (!log_is_whole())
        text += "\n\nThe log could not be written to its end. Is the disk full?";
    if (game_runs && !options.session.empty()) // not for a missing disc image, or another reason not to start at all
        text += "\n\nStart the game again: then it asks whether you want to go on from a few seconds before. If it does not ask, load your last save.\n\n"
                "If you want to report what has happened, send this folder. It has the log, the buttons you pressed, and your saves as they were at the start:\n" + text_of(options.session);
    else if (!options.log.empty())
        text += "\n\nMore about it stands in the log:\n" + text_of(options.log);
    show_message(text);
}

// The reason for the player. What a function of this program has said is a sentence of its own.
std::string reason_from(const Fault &fault)
{
    constexpr std::string_view said_here = "called a function of this program that failed: ";
    const std::string &all = fault.sentence;
    const std::string what = all.starts_with(said_here) ? all.substr(said_here.size()) : "it " + all;
    return "The game has stopped: " + what + (what.ends_with('.') ? "" : ".");
}

// Ends the game from outside, with a report of what it was doing.
void stop_after(double seconds)
{
    static HANDLE game;
    static double limit;
    limit = seconds;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &game, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(nullptr, 0, [](void *) -> DWORD {
        Sleep(static_cast<DWORD>(limit * 1000));
        for (; !failed; Sleep(20))
            interrupt_game(game, "was stopped from outside, because its time was over");
        return 0;
    }, nullptr, 0, nullptr));
}

// The folder for the memory cards can lie on a drive that is not there, or where this user may not write. The console starts without a card as well, and the game then says that it cannot
// save. False: the player does not want that.
bool have_place_for_cards()
{
    std::error_code problem;
    if (!options.plays() || options.cards.empty() || std::filesystem::create_directories(options.cards, problem) || !problem)
        return true;
    if (!ask("The folder for the memory cards cannot be made:\n" + text_of(options.cards) + "\n(" + problem.message() +
             ")\n\nWithout it the game cannot load and not save. Do you want to play without a memory card?"))
        return false;
    options.cards.clear();
    return true;
}

// The memory cards as they are at the start belong to the pressed buttons: only with both a run can be repeated. `cards`: where they are taken from.
void keep_cards(const std::filesystem::path &cards)
{
    if (options.session.empty() || cards.empty())
        return;
    std::error_code problem;
    std::filesystem::create_directories(cards, problem); // those of an earlier start may be missing
    std::filesystem::copy(cards, options.session / "cards", std::filesystem::copy_options::recursive, problem);
    if (problem)
        tell("The memory cards could not be copied beside the log: %s", problem.message().c_str());
}

// The settings that change what the game does, or when. The start that is gone through once more had its own.
struct Choices {
    std::string regional;
    bool quick_station, quick_transitions, steady_intro;
    bool operator==(const Choices &) const = default;
};
Choices choices_now()
{
    const auto &s = options.settings;
    return {options.program == american ? s.regional_selection() : std::string(), s.quick_station, s.quick_transitions, s.steady_intro};
}
Choices choices_of(const EarlierStart &start) { return {start.regional, start.quick_station, start.quick_transitions, start.steady_intro}; }

std::string not_offered; // why the player is not asked whether to go on, for the log

// The last start, if the game has stopped in it by itself and the player wants to go on from there; or the one that the command line names. `disc`: the player's.
std::optional<EarlierStart> start_to_go_on_from(DiscImage &disc)
{
    const bool is_told = !options.again.empty();
    if (!is_told && (!options.plays() || options.session.empty() || !options.input.empty()))
        return {};
    const auto last = is_told ? read_start(options.again) : last_start(options.session, options.program);
    if (is_told && !last)
        throw std::runtime_error("There is no complete start in " + text_of(options.again) + ".");
    const std::uint64_t minute = PictureClock::fields_in_a_minute();
    if (!last || (!is_told && (!last->stopped || last->fields < minute)))
        return {};
    if (last->release != options.program) {
        if (is_told)
            throw std::runtime_error("That start was made with another disc: the program on it has the name " + last->release + ".");
        return {};
    }
    platform::Settings then = options.settings;
    if (!choose_again(then, last->regional)) {
        not_offered = "The last start had content from another disc that this program does not know (" + last->regional + "), so nobody can go on from it";
        if (is_told)
            throw std::runtime_error(not_offered + ".");
        return {};
    }
    if (!last->fits(options.cards) || !last->hands_over_at()) {
        if (is_told)
            throw std::runtime_error("Somebody has saved since that start, so it is not possible to go on from its end.");
        return {};
    }
    const std::uint64_t minutes = (last->fields + minute / 2) / minute, minutes_to_wait = std::max<std::uint64_t>(1, (last->fields + minute * 5 / 2) / (minute * 5));
    const std::string stopped = "The game stopped last time, after " + std::to_string(minutes) + (minutes == 1 ? " minute. " : " minutes. ");
    try {
        if (options.program == american) // the same choices need the same second disc
            RegionalDisc(disc, then, options.settings_file.parent_path());
    } catch (const NoSecondDisc &lost) {
        if (is_told || !ask(stopped + "To go on from there, it needs the other disc that it was using.\n\n" + lost.why + "\n\nDo you want to start without going on? Then load your last save."))
            throw std::runtime_error(lost.why + "\n\nThe game was using this disc when it stopped. When its image is there again, the game can go on from that place.");
        not_offered = "Nobody can go on from the last start without the other disc that it was using";
        return {};
    }
    if (is_told || ask(stopped + "Do you want to go on from there?\n\nThe program then plays all of it once more by itself, very fast. That takes about " + std::to_string(minutes_to_wait) +
                       (minutes_to_wait == 1 ? " minute" : " minutes") + ". Five seconds before the place where it stopped the picture stands still, and you go on by pressing a button." +
                       (choices_of(*last) == choices_now() ? "" : "\n\nSome settings have been changed since then: what comes from another disc, or the shorter waiting times. "
                                                                  "This game goes on with those from last time. The new ones count from the next start.")))
        return last;
    return {};
}

// What the watchdog wants to know four times a second: how long may the game stand still now? Meanwhile the window says what the game waits for.
double patience_with(Screen &window)
{
    constexpr double worth_a_word = 2; // seconds
    const double waits = Waiting::lasts();
    window.say(waits > worth_a_word && !window.closed() ? Waiting::sentence() : std::string());
    if (window.closed()) // whoever has closed the window waits for nothing
        return 3;
    return waits > 0 || window.waits_for_player() || window.looks_for_card() ? Stillness::for_ever : 10;
}

int play()
{
    const Release &release = *release_of(options.program);
    PictureClock::set(release.pal ? PictureClock::Standard::pal : PictureClock::Standard::ntsc);
    // Two programs with the same memory cards would write over each other's saves. First of all, because the last start may be one that still goes.
    std::error_code ignored;
    const std::wstring cards = std::filesystem::weakly_canonical(options.cards, ignored).wstring(); // the same folder has several names
    const std::wstring name = L"ae3-port-" + std::to_wstring(std::hash<std::wstring>()(cards));
    if (options.plays() && CreateMutexW(nullptr, FALSE, name.c_str()) && GetLastError() == ERROR_ALREADY_EXISTS)
        throw std::runtime_error("The game is running already.");
    if (!have_place_for_cards())
        return 0;
    if (options.session.empty())
        open_log(options.log);
    // All that can be missing is opened before this start gets its folder. A start that cannot be leaves none.
    if (!std::filesystem::exists(options.disc, ignored))
        throw std::runtime_error("There is no file " + text_of(options.disc) + ", where the image of your disc should be." +
                                 (options.disc_from_settings ? " This place stands behind \"disc =\" in " + text_of(options.settings_file) + "." : ""));
    DiscImage disc(options.disc);
    const auto earlier = start_to_go_on_from(disc);
    const bool has_other_choices = earlier && choices_of(*earlier) != choices_now();
    if (earlier) {
        options.input = earlier->folder / "buttons.txt";
        options.date = earlier->date;
        options.settings.quick_station = earlier->quick_station;
        options.settings.quick_transitions = earlier->quick_transitions;
        options.settings.steady_intro = earlier->steady_intro;
        choose_again(options.settings, earlier->regional);
    }
    RegionalDisc regional = options.program == american ? RegionalDisc(disc, options.settings, options.settings_file.parent_path()) : RegionalDisc(disc);
    auto image = find_image(options.image, options.program);
    if (!image)
        throw std::runtime_error("Your disc is " + std::string(release.name) + ", and the folder " + text_of(options.image) + " has no game for it. Unpack the program once more, with all its files.");
    map = std::move(image->map);
    find_places();
    make_session(options, earlier ? earlier->folder : std::filesystem::path());
    if (!options.session.empty())
        open_log(options.log);
    tell("%s", about_this_program().c_str());
    for (const std::string &complaint : options.settings.complaints)
        tell("Settings, %s", complaint.c_str());
    if (!not_offered.empty())
        tell("%s", not_offered.c_str());
    const DateTime start = options.date.empty() ? date_of_windows() : date_from_text(options.date);
    tell("The console's clock starts at %04d-%02d-%02d %02d:%02d:%02d", start.year, start.month, start.day, start.hour, start.minute, start.second);
    keep_cards(earlier ? earlier->folder / "cards" : options.cards);
    const bool on_a_copy = earlier && !options.session.empty() && !options.cards.empty(); // of the cards, until the player takes over
    const auto copy = options.session / "cards on the way";
    if (on_a_copy)
        std::filesystem::copy(options.session / "cards", copy, std::filesystem::copy_options::recursive);
    tell("%s%s, %s", disc_notice, release.program, release.name);
    regional.tell_choices();
    World world(regional, start, on_a_copy ? copy : options.cards);
    if (!options.session.empty())
        world.note_saves_in(options.session / "cards.txt");
    if (options.input == "-")
        world.steered([] { hardware.stop_at_field(hardware.fields() + 1); });
    else if (!options.input.empty())
        world.play(options.input);
    if (earlier) {
        world.hand_over_at(earlier->hands_over_at());
        if (on_a_copy)
            world.then_use_cards(options.cards);
        tell("%s%s once more, up to field %llu", goes_through, text_of(earlier->folder.filename()).c_str(), static_cast<unsigned long long>(earlier->hands_over_at()));
        if (has_other_choices)
            tell("What comes from another disc, and the shorter waiting times, are those of that start, until this one ends: the settings have been changed since");
    }
    if (!options.record.empty() || !options.session.empty())
        world.record(!options.record.empty() ? options.record : options.session / "buttons.txt");
    load_image(image->folder / "game.elf", map);
    load_program(options.program, disc.read_file(options.program));
    tell("The game image has %zu functions, arithmetic %s, calls by %s", map.functions.size(), map.arithmetic.c_str(), map.link.c_str());
    if (!options.patches.empty())
        patch(map, options.patches);
    clear_code(map);
    write_jumps(map);
    write_jump(destroy, map.find(call_destructors)->at); // all that this piece of assembly does
    add_entry([](GameCall &call) {
        stop_game(call, Fault::Kind::missing_piece, "needs " + std::string(at<const char>(call.integers[0])) + ", a piece that is missing in the game image");
    });
    answer_kernel_calls(map);
    for (const Note &note : notes)
        write_watch(note.function, log_note);
    for (const Address end : {leave_program, abort_program})
        write_watch(end, log_note);
    if (options.settings.steady_intro && map.find(stage_setup) && map.find(display)) {
        tell("%s", intro_notice);
        stage_entry.emplace();
        write_watch(stage_setup, intro_call);
    }
    if ((stage_entry || options.plays()) && map.find(display))
        write_watch(display, intro_call);
    if (options.program == american && options.settings.title == "jp" && map.find(logo_step))
        write_watch(logo_step, move_logo);
    watch_calls(options.watch);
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
        watch_first_calls(map, options.coverage);
    close_jumps(map);
    if (!options.coverage.empty())
        keep_watched_jumps_open(map);
    watch_faults(map);
    static Screen *window; // for the next function
    on_fault([](const Fault &fault) {
        failed = true;
        if (window && window->closed()) {
            closing = true;
            if (fault.kind == Fault::Kind::interrupted) // because the game stood still
                tell("%s", fault.report.c_str());
            return tell("The player has closed the window");
        }
        reason = reason_from(fault);
        tell("%s", fault.report.c_str());
        tell_last_calls();
        tell("Threads:\n%s", kernel.describe_threads().c_str());
        tell_remembered();
        std::fprintf(stderr, "%s", fault.report.c_str());
    });
    if (!options.strict())
        oddities.go_on([](const std::string &line) { tell("Goes on after this: %s", line.c_str()); }, place_in_game);
    kernel.on_step([](const Kernel::Step &step) { tell("%s", step.done); });

    // Sound and controllers first, the window last: when the game ends, the window goes first and the sound fades away.
    std::optional<platform::Speaker> speaker;
    std::optional<platform::Pads> pads;
    if (options.plays()) {
        speaker.emplace(options.settings.volume / 100.0, options.settings.mute, platform::make_windows_sound, PictureClock::seconds_of_a_field());
        pads.emplace(platform::Pads::Options{.keys = options.settings.keys, .in_background = options.settings.controllers_in_background, .focused = {}, .key_down = {}});
        world.use(*pads);
        SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED); // a controller does not keep Windows from switching the screen off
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
    std::optional<Pictures> pictures;
    std::optional<Screen> screen;
    if (options.draw == "slow")
        pictures.emplace(options.pictures.empty() ? "pictures" : options.pictures, options.every);
    else if (options.draw != "none")
        screen.emplace(Screen::Options{.hidden = options.draw == "hidden", .kei_jacket = options.settings.kei_jacket, .pal = release.pal,
                                       .screen_size = map.places.here(0x00649DC8),
                                       .pictures = options.pictures, .every = options.every, .from = options.pictures_from,
                                       .scale = options.draw == "hidden" && !options.settings.scale ? 3 : options.settings.scale,
                                       .width = options.settings.width, .height = options.settings.height, .card = options.settings.card, .lose_card_at = options.lose_card,
                                       .full_screen = options.settings.full_screen, .show_speed = options.settings.show_speed,
                                       .marks = options.session,
                                       .way_to_player = earlier ? std::function<double()>([&world] { return world.way_to_player(); }) : nullptr,
                                       .pressed = [&pads] { return pads && (pads->read(0).buttons || pads->read(1).buttons); }});
    window = screen ? &*screen : nullptr;
    speed.into_log(options.plays());
    watch_loops();
    if (options.fields)
        hardware.stop_at_field(options.fields);
    if (options.seconds > 0)
        stop_after(options.seconds);
    std::optional<Watchdog> watchdog;
    if (options.plays()) {
        regional.wait_until_it_is_back([] { return window->closed(); });
        watchdog.emplace([] { return patience_with(*window); }, [](const std::string &sentence) { window->closed() ? tell("%s", sentence.c_str()) : tell_the_end(sentence); });
    }
    std::optional<Profile> profile, profile_of_drawing;
    if (!options.profile.empty()) {
        profile.emplace(options.profile, map, options.profile_from);
        auto second = options.profile;
        if (screen)
            screen->on_drawing_thread([&] { profile_of_drawing.emplace(second.replace_filename("drawing-" + second.filename().string()), map, options.profile_from); });
    }
    game_runs = true;
    const bool ended = kernel.run(start_up(), stack_size);
    profile.reset();
    profile_of_drawing.reset();
    watchdog.reset();
    stop_watching_loops();
    if (!options.memory.empty()) { // from address 0 on; what belongs to the kernel is empty
        std::ofstream out(options.memory, std::ios::binary);
        out.seekp(ram.start);
        out.write(at<const char>(ram.start), ram.size());
    }
    for (const Loop &loop : loops())
        tell("A loop that waits was interrupted %llu times: %s", static_cast<unsigned long long>(loop.count), map.describe(loop.place).c_str());
    const auto looks = cost_of_loops();
    const std::string looked = std::to_string(looks.looks) + " looks for loops that wait, " + std::to_string(looks.steps) + " steps";
    options.plays() ? tell("%s", looked.c_str()) : static_cast<void>(std::printf("%s\n", looked.c_str())); // depends on this PC, and the log of a test is the same each time
    const auto uses = hardware.uses();
    for (std::size_t i = 0; i < std::min<std::size_t>(uses.size(), 12); i++)
        tell("%llu times %s: %s", static_cast<unsigned long long>(uses[i].count), Hardware::name(uses[i].address).c_str(), map.describe(uses[i].instruction).c_str());
    tell("%llu fields, %llu drawing lists", static_cast<unsigned long long>(hardware.fields()), static_cast<unsigned long long>(graphics.lists()));
    tell("%llu accesses to hardware registers, %llu to null pointers", static_cast<unsigned long long>(hardware.accesses()),
         static_cast<unsigned long long>(null_use_count()));
    if (const auto odd_places = oddities.counts(); !odd_places.empty()) {
        tell("%llu times the game went on after something that is not known here:", static_cast<unsigned long long>(oddities.count()));
        for (const auto &[what, times] : odd_places)
            tell("  %llu times: %s", static_cast<unsigned long long>(times), what.c_str());
    }
    speed.tell_all();
    if (speaker) {
        const auto s = speaker->state();
        tell("Sound: %s, %.0f ms from the game to the ear, %u gaps of the game, %u times a little played again because it was late, %u gaps of the device, %u parts left out, %llu samples lost",
             s.device.empty() ? "no device" : ("\"" + s.device + "\"").c_str(), s.delay * 1000, s.gaps, s.again, s.device_gaps, s.leaps, static_cast<unsigned long long>(s.lost));
    }
    if (pads)
        for (const std::string &name : pads->names())
            tell("Controllers: %s", name.c_str());
    window = nullptr;
    screen.reset();
    if (closing)
        return 0;
    if (ended && !failed) { // main() has come back, which it never does by itself
        tell("Threads:\n%s", kernel.describe_threads().c_str());
        tell_remembered();
        reason = "The game has stopped: it has ended itself, with the number " + std::to_string(kernel.ended_with()) + ".";
    }
    tell_the_end(reason.empty() ? "The game has stopped, and nothing says why." : reason);
    return 3;
}

} // namespace

int main()
{
    std::setlocale(LC_CTYPE, ".UTF-8"); // for std::filesystem: folders can have names with letters that the language of this Windows does not have
    no_silent_end(tell_the_end);
    on_own_fault(tell_the_end);
    on_no_space([](const std::string &sentence) {
        if (somebody_plays())
            show_message(sentence);
    });
    claim_address_space();
    try {
        if (only_answers())
            return 0;
        options = read_options();
        have_options = true;
        return have_disc(options) ? play() : 0;
    } catch (const std::exception &problem) {
        tell_the_end(problem.what());
        return 1;
    }
}
