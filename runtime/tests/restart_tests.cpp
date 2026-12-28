// A player's next start gets the same folders, even with spaces and a final backslash.
#include "check.h"
#include "log.h"
#include "memory.h"
#include "program/restart.h"

#include <windows.h>

#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

int wmain(int count, wchar_t **words)
{
    auto log = std::filesystem::temp_directory_path() / "ae3-last.log";
    if (count == 3 && std::wstring_view(words[1]) == L"--wait") {
        if (!ae3::started_again()) return ae3::start_again({}, log);
        HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, words[2]);
        CHECK(ready && SetEvent(ready));
        Sleep(8000); // the test ends the waiting process while this one is still running
        return 0;
    }
    if (ae3::started_again()) {
        // Windows can use this address before main. If the next game has to relaunch to get it,
        // the old window waits for the wrong process and that one got permission to come to the front.
        CHECK(!VirtualAlloc(ae3::at<void>(ae3::ram.start), 0x10000, MEM_RESERVE, PAGE_NOACCESS));
        ae3::claim_address_space();
        CHECK(count == 5);
        CHECK(std::wstring_view(words[1]) == L"--settings" && std::wstring_view(words[2]) == L"a b.ini");
        CHECK(std::wstring_view(words[3]) == L"--mods" && std::wstring_view(words[4]) == L"my mods\\");
        wchar_t id[16]{};
        CHECK(GetEnvironmentVariableW(L"AE3_RESTART_TEST", id, 16));
        HANDLE once = OpenEventW(SYNCHRONIZE, FALSE, (L"ae3_again_" + std::wstring(id)).c_str());
        CHECK(once);
        if (WaitForSingleObject(once, 0) == WAIT_OBJECT_0) return ae3::start_again({}, log);
        return 37;
    }
    // An outside program (the launcher) only knows the first process.
    const std::wstring name = L"ae3_wait_" + std::to_wstring(GetCurrentProcessId());
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    auto command = L"\"" + std::wstring(words[0]) + L"\" --wait " + name;
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION first{};
    CHECK(ready && CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &first));
    CHECK(WaitForSingleObject(ready, 5000) == WAIT_OBJECT_0);
    CHECK(TerminateProcess(first.hProcess, 1) && WaitForSingleObject(first.hProcess, 3000) == WAIT_OBJECT_0);
    CloseHandle(first.hThread);
    CloseHandle(first.hProcess);
    CloseHandle(ready);
    const auto end = GetTickCount64() + 2000;
    while (HANDLE there = OpenEventW(SYNCHRONIZE, FALSE, name.c_str())) {
        CloseHandle(there);
        CHECK(GetTickCount64() < end);
        Sleep(20);
    }
    // A previous process that can no longer be reached is a failed start, not a game that ended normally.
    CHECK(SetEnvironmentVariableW(L"AE3_PORT_WAITS_FOR_GAME", L"0"));
    bool failed = false;
    try {
        ae3::start_again({}, log);
    } catch (const std::runtime_error &) {
        ae3::tell("The second start failed.");
        ae3::close_log();
        std::string line;
        std::getline(std::ifstream(log), line);
        failed = line.ends_with("The second start failed.");
        std::filesystem::remove(log);
    }
    CHECK(failed);
    CHECK(SetEnvironmentVariableW(L"AE3_PORT_WAITS_FOR_GAME", nullptr));
    // Restart a second time. The launcher still waits for the exit code of the last game.
    const auto id = std::to_wstring(GetCurrentProcessId());
    CHECK(SetEnvironmentVariableW(L"AE3_RESTART_TEST", id.c_str()));
    HANDLE once = CreateEventW(nullptr, FALSE, TRUE, (L"ae3_again_" + id).c_str());
    CHECK(once && ae3::start_again({}, log) == 37 && WaitForSingleObject(once, 0) == WAIT_TIMEOUT);
    CloseHandle(once);
}
