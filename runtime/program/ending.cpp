#include "ending.h"

#include "again.h"
#include "faults.h"
#include "frame_rate.h"
#include "graphics.h"
#include "hardware.h"
#include "kernel.h"
#include "log.h"
#include "loops.h"
#include "mods/code.h"
#include "oddities.h"
#include "options.h"
#include "player.h"
#include "question.h"
#include "screen.h"
#include "speed.h"
#include "waiting.h"
#include "watching.h"

#include "platform/pads.h"
#include "platform/speaker.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace ae3 {
namespace {

// The reason for the player. What a function of this program has said is a sentence of its own.
std::string reason_from(const Fault &fault)
{
    constexpr std::string_view said_here = "called a function of this program that failed: ";
    const std::string &all = fault.sentence;
    const std::string what = all.starts_with(said_here) ? all.substr(said_here.size()) : "it " + all;
    return std::string(game_stopped) + ": " + what + (what.ends_with('.') ? "" : ".");
}

} // namespace

// What ends the program although nobody has asked for it: one sentence in the log, and for a player the same in a window.
void Ending::tell_the_end(const std::string &sentence)
{
    tell("%s", sentence.c_str());
    const std::string_view mod = stopped_in.load();
    start_file.stopped(mod);
    std::fprintf(stderr, "%s\n", sentence.c_str());
    std::fflush(stderr);
    if (!(options ? options->plays() : somebody_plays()))
        return;
    std::string text = sentence;
    if (!log_is_whole())
        text += "\n\nThe log could not be written to its end. Is the disk full?";
    if (game_runs && !options->session.empty()) // not for a missing disc image, or another reason not to start at all
        text += std::string(has_start_file && !mod.empty()
                                ? "\n\nStart the game again: then you can play without the mod."
                                : "\n\nStart the game again: then it asks whether you want to go on from a few seconds before. "
                                  "If it does not ask, load your last save.") +
                "\n\nIf you want to report what has happened, send this folder" + (mod.empty() ? "" : " to the maker of the mod") +
                ". It has the log, the buttons you pressed, and your saves as they were at the start:\n" + text_of(options->session);
    else if (options && !options->log.empty())
        text += "\n\nMore about it stands in the log:\n" + text_of(options->log);
    questions.tell(text);
}

// One sentence more, if a mod has to do with it. It also says to the next start which one to leave out, if that is certain.
std::string Ending::about_the_mod_in(const Fault &fault, const mods::List &list_of_mods, const mods::Code *code_of_mods)
{
    const auto blame = code_of_mods ? code_of_mods->blame(fault) : std::nullopt;
    if (!blame)
        return {};
    const auto mod = std::find_if(list_of_mods.on.begin(), list_of_mods.on.end(), [&](const mods::Mod &m) { return m.id == blame->mod; });
    const std::string name = "\"" + (mod == list_of_mods.on.end() ? blame->mod : mod->name) + "\"";
    if (!blame->sure)
        return " The mod " + name + " may have to do with it.";
    if (mod != list_of_mods.on.end())
        stopped_in = mod->id.c_str();
    return " That was in the mod " + name + ".";
}

void Ending::fault(const Fault &fault, const mods::List &list_of_mods, const mods::Code *code_of_mods)
{
    failed = true;
    if (window && window->closed()) {
        closing = true;
        if (fault.kind == Fault::Kind::interrupted) { // because the game stood still
            tell("%s", fault.report.c_str());
            if (!list_of_mods.on.empty() && !closed_while_waiting) { // few people wait for the watchdog, and the next start has to know it all the same
                tell("The game stood still.%s", about_the_mod_in(fault, list_of_mods, code_of_mods).c_str());
                start_file.stopped(stopped_in.load());
            }
        }
        return tell("%s", window_closed);
    }
    reason = reason_from(fault) + (hardware.stopped_at_field() ? "" : about_the_mod_in(fault, list_of_mods, code_of_mods));
    start_file.stopped(stopped_in.load()); // now, because the end of the window or of the graphics driver can take a while, or never come
    tell("%s", fault.report.c_str());
    watching::tell_last_calls();
    tell("Threads:\n%s", kernel.describe_threads().c_str());
    tell_remembered();
    std::fprintf(stderr, "%s", fault.report.c_str());
}

// Ends the game from outside, with a report of what it was doing.
void Ending::stop_after(double seconds)
{
    static HANDLE game;
    static double limit;
    limit = seconds;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &game, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(nullptr, 0, [](void *owner) -> DWORD {
        Sleep(static_cast<DWORD>(limit * 1000));
        for (; !static_cast<Ending *>(owner)->failed; Sleep(20))
            interrupt_game(game, "was stopped from outside, because its time was over");
        return 0;
    }, this, 0, nullptr));
}

// What the watchdog wants to know four times a second: how long may the game stand still now? Meanwhile the window says what the game waits for.
double Ending::patience()
{
    constexpr double worth_a_word = 2; // seconds
    const double lasts = Waiting::lasts();
    window->say(lasts > worth_a_word && !window->closed() ? Waiting::sentence() : std::string());
    if (hardware.fields() >= PictureClock::fields_in_a_minute() / 6) // ten seconds
        start_file.runs();
    const bool file_or_card = lasts > 0 || window->looks_for_card();
    const bool player = window->waits_for_player();
    if (window->closed()) { // whoever has closed the window waits for nothing
        closed_while_waiting = closed_while_waiting || file_or_card || player;
        return 3;
    }
    const bool waits = file_or_card || (player && !window->same_menu_picture());
    return waits ? Stillness::for_ever : 10;
}

void Ending::report(const GameMap &map, const platform::Speaker *speaker, const platform::Pads *pads) const
{
    if (!options->memory.empty() && options->watch.empty()) // the dump includes the port's jump table
        frame_rate::stop();
    if (!options->memory.empty()) { // from address 0 on; what belongs to the kernel is empty
        std::ofstream out(options->memory, std::ios::binary);
        for (const Range range : {ram, drawing_memory()})
            if (range.size()) {
                out.seekp(range.start);
                out.write(at<const char>(range.start), range.size());
            }
    }
    for (const Loop &loop : loops())
        tell("A loop that waits was interrupted %llu times: %s", static_cast<unsigned long long>(loop.count), map.describe(loop.place).c_str());
    const auto looks = cost_of_loops();
    const std::string looked = std::to_string(looks.looks) + " looks for loops that wait, " + std::to_string(looks.steps) + " steps";
    options->plays() ? tell("%s", looked.c_str()) : static_cast<void>(std::printf("%s\n", looked.c_str())); // depends on this PC, and the log of a test is the same each time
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
}

int Ending::finish(bool ended)
{
    if (closing) {
        start_file.ended();
        stopped_in = ""; // a restart can fail after the list of mods is gone
        return 0;
    }
    if (ended && !failed) { // main() has come back, which it never does by itself
        tell("Threads:\n%s", kernel.describe_threads().c_str());
        tell_remembered();
        reason = std::string(game_stopped) + ": it has ended itself, with the number " + std::to_string(kernel.ended_with()) + ".";
    }
    tell_the_end(reason.empty() ? std::string(game_stopped) + ", and nothing says why." : reason);
    return 3;
}

} // namespace ae3
