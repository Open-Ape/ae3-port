#include "player.h"

#include "again.h"
#include "faults.h"
#include "hardware.h"

#include <windows.h>
#include <crtdbg.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <thread>
#include <utility>

namespace ae3 {
namespace {

void (*say_last_words)(const std::string &);
std::atomic<DWORD> teller; // the thread that says why the program ends

// The first reason stays until the player has read it. A thread that fails meanwhile ends alone.
[[noreturn]] void end_with(const std::string &sentence)
{
    DWORD first = 0;
    if (teller.compare_exchange_strong(first, GetCurrentThreadId())) {
        if (say_last_words)
            say_last_words(sentence);
    } else if (first != GetCurrentThreadId())
        ExitThread(4);
    TerminateProcess(GetCurrentProcess(), 4);
    std::abort();
}

// Comes on a thread of its own. If the one that says why has made the mistake, nobody else would end the program.
void own_fault(const std::string &sentence, unsigned long thread)
{
    if (teller == thread)
        TerminateProcess(GetCurrentProcess(), 4);
    end_with(sentence);
}

std::string place_of(const void *address) // module and distance: with the file of symbols this is a line of the source
{
    HMODULE module = nullptr;
    wchar_t name[MAX_PATH]{};
    char text[MAX_PATH + 40];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const wchar_t *>(address), &module))
        module = nullptr;
    if (!module || !GetModuleFileNameW(module, name, MAX_PATH)) {
        std::snprintf(text, sizeof text, "%p", address);
        return text;
    }
    const wchar_t *file = wcsrchr(name, L'\\');
    std::snprintf(text, sizeof text, "%ls+0x%llX", file ? file + 1 : name,
                  static_cast<unsigned long long>(static_cast<const char *>(address) - reinterpret_cast<const char *>(module)));
    return text;
}

LONG WINAPI unhandled(EXCEPTION_POINTERS *e)
{
    char number[16];
    std::snprintf(number, sizeof number, "0x%08lX", e->ExceptionRecord->ExceptionCode);
    end_with(std::string(game_stopped) + ": this program has a mistake: exception " + number + " at " + place_of(e->ExceptionRecord->ExceptionAddress));
}

[[noreturn]] void terminated(const char *how)
{
    std::string what = std::string(game_stopped) + ": this program has a mistake: it called " + how + ".";
    if (const auto problem = std::current_exception()) {
        try {
            std::rethrow_exception(problem);
        } catch (const std::exception &e) {
            what = std::string(game_stopped) + ": this program has a mistake: nobody has caught \"" + e.what() + "\"";
        } catch (...) {
        }
    }
    end_with(what);
}

} // namespace

void no_silent_end(void (*last_words)(const std::string &))
{
    say_last_words = last_words;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_error_mode(_OUT_TO_STDERR);
    for ([[maybe_unused]] const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
    std::set_terminate([] { terminated("std::terminate"); }); // for this thread only
    std::signal(SIGABRT, [](int) { terminated("abort"); }); // on another thread the exception is still at hand here
    SetUnhandledExceptionFilter(unhandled);
    on_own_fault(own_fault);
}

Stillness::Verdict Stillness::look(double now, std::uint64_t field, double patience)
{
    // Looks are counted, not the time between them. A program that was frozen, with the whole PC or alone, does not look: that is not the game's fault.
    constexpr double longest_step = 0.5;
    const double passed = std::min(now - std::exchange(last_, now), longest_step);
    const bool other = field != std::exchange(field_, field), changed = patience != std::exchange(patience_, patience);
    if (other || changed || patience == for_ever) {
        still_ = 0;
        return Verdict::fine;
    }
    still_ += passed;
    return still_ < patience ? Verdict::fine : still_ > patience + 5 ? Verdict::hopeless : Verdict::too_long;
}

struct Watchdog::Parts {
    HANDLE game = nullptr, stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::function<double()> patience;
    std::function<void(const std::string &)> hopeless;
    std::thread thread;

    static double now() // without the time in which the PC sleeps
    {
        ULONGLONG time;
        QueryUnbiasedInterruptTime(&time);
        return static_cast<double>(time) * 1e-7;
    }
    void run()
    {
        Stillness stillness;
        bool tried = false, asked = false;
        while (WaitForSingleObject(stop, 250) == WAIT_TIMEOUT) {
            const double seconds = patience();
            const auto verdict = stillness.look(now(), hardware.fields(), seconds);
            if (IsDebuggerPresent() || teller) // the game may stand still while the player reads
                stillness.forget();
            else if (verdict == Stillness::Verdict::hopeless && hopeless) { // it is not in the game's code, and does not come back to it
                DWORD first = 0;
                if (!teller.compare_exchange_strong(first, GetCurrentThreadId())) continue;
                hopeless(std::string(game_stopped) + ": this program has not come back to it for " + std::to_string(static_cast<int>(seconds + 5)) + " seconds.");
                TerminateProcess(GetCurrentProcess(), 5);
            } else if (verdict == Stillness::Verdict::fine) {
                if (std::exchange(tried, false))
                    forget_interruption(); // it was only slow
                asked = false;
            } else if (!asked) {
                tried = true;
                asked = interrupt_game(game, "has not come to the end of a picture for " + std::to_string(static_cast<int>(seconds)) + " seconds");
            }
        }
    }
};

Watchdog::Watchdog(std::function<double()> patience, std::function<void(const std::string &)> hopeless) : parts_(new Parts)
{
    parts_->patience = std::move(patience);
    parts_->hopeless = std::move(hopeless);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &parts_->game, 0, FALSE, DUPLICATE_SAME_ACCESS);
    parts_->thread = std::thread([p = parts_] { p->run(); });
}

Watchdog::~Watchdog()
{
    SetEvent(parts_->stop);
    parts_->thread.join();
    CloseHandle(parts_->stop);
    CloseHandle(parts_->game);
    delete parts_;
}

} // namespace ae3
