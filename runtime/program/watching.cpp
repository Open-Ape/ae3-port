#include "watching.h"

#include "again.h"
#include "call.h"
#include "faults.h"
#include "frame_rate.h"
#include "hardware.h"
#include "image.h"
#include "jumps.h"
#include "kernel_calls.h"
#include "log.h"
#include "loops.h"
#include "options.h"
#include "stage_entry.h"
#include "which_disc.h"

#include <cstdio>
#include <cstring>
#include <mutex>

namespace ae3::watching {
namespace {

// Entry points from the game have no argument for the program that watches them.
const GameMap *map;
Jumps *jumps;

// Places in the game, by their American addresses. find_places() puts those of the release that runs in their place.
//
// What the start-up code of the original (src/asm/crt0.S in the decompilation) does before main() and after it. The registers and
// the memory that it clears are clear already.
Address fill_stack = 0x001036D8, set_up_heap = 0x00435AB0, prepare_library = 0x0043FE58, register_exceptions = 0x001000A0, call_constructors = 0x00428AB8,
        call_at_exit = 0x00428B80, call_destructors = 0x00100000, destroy = 0x00628234, game_main = 0x001037E8, leave_program = 0x00428CB8;
Address arguments = 0x0072D6C0, heap = 0x00772910;
constexpr std::uint32_t heap_size = 0x10000;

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
    const Address reset = map->places.release == japanese ? 0x368 : 0x378;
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
    call.next = jumps->go_on(call.address());
}

// For looking for mistakes: the calls of some functions with their first arguments, and who called.
void log_call(GameCall &call)
{
    check_intro(call); // an explicit --watch replaces the usual handler
    tell("%s(%X, %X, %X, %X) from %s", map->find(call.address())->name.c_str(), static_cast<unsigned>(call.integers[0]),
         static_cast<unsigned>(call.integers[1]), static_cast<unsigned>(call.integers[2]), static_cast<unsigned>(call.integers[3]),
         map->describe(static_cast<Address>(call.return_address)).c_str());
    if (!frame_rate::handle(call))
        call.next = jumps->go_on(call.address());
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

// The area that the game has entered last, by the folder of its files. The game's thread notes it, and the one that draws asks (--textures-out).
std::mutex area_lock;
std::string last_area;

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
                const std::lock_guard hold(area_lock);
                last_area = std::filesystem::path(name).parent_path().filename().string();
            }
        }
    if (call.address() == leave_program || call.address() == abort_program)
        tell("The game calls %s. Functions on the stack, the last call first:\n%s", call.address() == abort_program ? "abort" : ("exit with " + std::to_string(static_cast<int>(call.integers[0]))).c_str(),
             functions_on_stack(call).c_str());
    call.next = jumps->go_on(call.address());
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
    call.next = jumps->go_on(call.address());
}

Address in_a_loop_that_waits = 0x004388F8; // sceSifGetSreg: such a loop is only recognised if it stays in the game

void watch_all()
{
    last_calls.resize(last_calls_kept);
    for (const Function &f : map->functions)
        if (f.address != in_a_loop_that_waits && jumps->is_free(f.address))
            jumps->watch(f.address, remember_call);
}

void watch_calls(const std::string &addresses)
{
    if (addresses == "all")
        return watch_all();
    for (std::size_t i = 0; i < addresses.size(); i += 9)
        jumps->watch(static_cast<Address>(std::stoul(addresses.substr(i, 8), nullptr, 16)), log_call);
}

bool title_seen = false;
void first_title(GameCall &call)
{
    crossings = crossings - 1;
    title_seen = true;
    call.next = jumps->go_on(call.address());
    jumps->stop_watching(call.address());
}

} // namespace

void find_places(const GameMap &game)
{
    map = &game;
    const auto here = [](Address american) {
        const Address place = map->places.here(american);
        if (!place) {
            char number[12];
            std::snprintf(number, sizeof number, "%08X", american);
            throw std::runtime_error("The game image for " + map->places.release + " does not say where " + number + " is. It does not belong to this program.");
        }
        return place;
    };
    for (Address *const place : {&fill_stack, &set_up_heap, &prepare_library, &register_exceptions, &call_constructors, &call_at_exit, &call_destructors, &destroy, &game_main,
                                 &leave_program, &arguments, &heap, &stage_setup, &display, &active_display, &abort_program, &in_a_loop_that_waits})
        *place = here(*place);
    for (Note &note : notes)
        note.function = here(note.function);
}

void install(Jumps &calls, const Options &options, bool pal)
{
    jumps = &calls;
    jumps->same_as(destroy, call_destructors); // all that this piece of assembly does
    answer_kernel_calls(*map, *jumps);
    for (const Note &note : notes)
        jumps->watch(note.function, log_note);
    for (const Address end : {leave_program, abort_program})
        jumps->watch(end, log_note);
    if (options.settings.steady_intro && map->find(stage_setup) && map->find(display)) {
        tell("%s", intro_notice);
        stage_entry.emplace();
        jumps->watch(stage_setup, intro_call);
    }
    if ((stage_entry || options.plays()) && map->find(display))
        jumps->watch(display, intro_call);
    if (options.settings.fps != "original")
        frame_rate::install(map->places, *jumps, pal);
    if (options.settings.mods_hint && options.plays()) {
        const Address title = map->places.here(0x0022F058); // Title_run, once, whatever the player chose at startup
        if (title && map->find(title) && jumps->is_free(title))
            jumps->watch(title, first_title);
    }
    watch_calls(options.watch);
}

std::vector<Kernel::Step> start_up()
{
    // The kernel leaves the arguments of the program there: their number, up to 16 addresses, the text.
    const std::string name = "cdrom0:\\" + map->places.release + ";1";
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
        {leave_program, {}, program_ended, true},
    };
}

bool at_title() { return title_seen; }

std::string area()
{
    const std::lock_guard hold(area_lock);
    return last_area;
}

void tell_last_calls()
{
    for (std::uint64_t i = calls_seen > last_calls_kept ? calls_seen - last_calls_kept : 0; i < calls_seen; i++) {
        const LastCall &c = last_calls[i % last_calls_kept];
        tell("sp %08llX  %s(%X, %X, %X, %X) from %s", static_cast<unsigned long long>(c.stack), map->describe_start(c.function).c_str(), c.arguments[0], c.arguments[1],
             c.arguments[2], c.arguments[3], map->describe(c.from).c_str());
    }
}

} // namespace ae3::watching
