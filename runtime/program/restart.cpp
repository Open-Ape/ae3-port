#include "restart.h"

#include "log.h"
#include "memory.h"

#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <stdexcept>
#include <string>

namespace ae3 {
namespace {

// Only the first process stays alive for the launcher. Later ones ask it for another start before giving back their window.
constexpr auto waiting = L"AE3_PORT_WAITS_FOR_GAME";
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

// The command line has already passed read_options: each name is followed by one value.
// Quote even an empty value. Before a quote, Windows reads two backslashes as one.
std::wstring next_command()
{
    int count = 0;
    const std::unique_ptr<wchar_t *, decltype(&LocalFree)> words(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!words) throw std::runtime_error("Windows cannot read the command for the next start.");
    std::wstring command;
    const auto add = [&](std::wstring_view word) {
        command += command.empty() ? L"\"" : L" \"";
        std::size_t slashes = 0;
        for (wchar_t c : word) {
            if (c == L'"') command.append(slashes + 1, L'\\');
            command += c;
            slashes = c == L'\\' ? slashes + 1 : 0;
        }
        command.append(slashes, L'\\') += L'"';
    };
    std::wstring program(32768, L'\0');
    program.resize(GetModuleFileNameW(nullptr, program.data(), static_cast<DWORD>(program.size())));
    if (program.empty()) throw std::runtime_error("Windows cannot find the program to start it again.");
    add(program);
    for (int i = 1; i + 1 < count; i += 2) {
        const std::wstring_view name = words.get()[i], value = words.get()[i + 1];
        if (name == L"--again" || name == L"--without" || (name == L"--mods" && value == L"off")) continue;
        add(name), add(value);
    }
    return command;
}

BOOL CALLBACK still_waiting(HWND window, LPARAM process)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != static_cast<DWORD>(process) || !IsWindowVisible(window)) return TRUE;
    wchar_t kind[32]{};
    GetClassNameW(window, kind, 32);
    return wcscmp(kind, L"ae3_window") && wcscmp(kind, L"#32770");
}

Handle run(bool wait_for_window)
{
    // The process that gets permission must be the one with the window. start_reserved gives it the game's
    // addresses before it can need another process, and puts it in the first process's job from the start.
    const auto child = start_reserved(next_command(), nullptr, nullptr, nullptr, CREATE_NO_WINDOW);
    Handle process(child.handle, CloseHandle);
    AllowSetForegroundWindow(child.id);
    if (wait_for_window) {
        const auto end = GetTickCount64() + 5000;
        while (GetTickCount64() < end && EnumWindows(still_waiting, child.id) && WaitForSingleObject(child.handle, 25) == WAIT_TIMEOUT) {}
    }
    return process;
}

} // namespace

bool started_again() { return GetEnvironmentVariableW(waiting, nullptr, 0) != 0; }

int start_again(std::shared_ptr<void> window, std::filesystem::path &log)
try {
    close_log(); // the next game may write to the same file (--log)
    const bool child = started_again();
    wchar_t first[16]{};
    if (child) GetEnvironmentVariableW(waiting, first, 16);
    const std::wstring id = child ? first : std::to_wstring(GetCurrentProcessId());
    const auto event = [&](const wchar_t *what) {
        const std::wstring name = L"ae3-" + id + what;
        return Handle(child ? OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, name.c_str()) : CreateEventW(nullptr, FALSE, FALSE, name.c_str()), CloseHandle);
    };
    const auto request = event(L"-restart"), ready = event(L"-ready");
    if (!request || !ready) throw std::runtime_error("Windows cannot prepare another start of the game.");
    if (child) {
        AllowSetForegroundWindow(wcstoul(first, nullptr, 10));
        if (!SetEvent(request.get())) throw std::runtime_error("Windows cannot ask for another start of the game.");
        WaitForSingleObject(ready.get(), 5000);
        return 0;
    }
    if (!SetEnvironmentVariableW(waiting, id.c_str()))
        throw std::runtime_error("Windows cannot prepare another start of the game.");
    SetThreadExecutionState(ES_CONTINUOUS);
    auto game = run(window != nullptr);
    window.reset();
    for (;;) {
        const HANDLE events[]{game.get(), request.get()};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            DWORD result = 1;
            GetExitCodeProcess(game.get(), &result);
            return static_cast<int>(result);
        }
        auto next = run(true);
        SetEvent(ready.get());
        game = std::move(next);
    }
} catch (const std::exception &) {
    // Keep the last game's log intact and give the failure a log of its own.
    log.replace_filename("restart-" + std::to_string(GetCurrentProcessId()) + ".log");
    try {
        open_log(log);
    } catch (const std::exception &) {
        log.clear();
    }
    throw;
}

} // namespace ae3
