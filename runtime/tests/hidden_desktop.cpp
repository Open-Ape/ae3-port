// Runs a program on a desktop of its own that no screen shows, so that its window can be tried while somebody works on the PC: nothing appears, and
// it neither gets the focus nor the keys.
//   hidden_desktop <seconds> [resize] [fullscreen] [minimize] [restore] [mark] [answers=<y or n for each question>] [choose=<file>] -- <command>
// Prints every window that the program opens, and the text of message windows, which it closes. Its questions get the answers behind "answers=", one after the other, and yes when
// there is none left. Where the program asks for a file, it gets the next one that is named behind "choose=", and none when there is no more. With the other words it does these
// things to the program's window, one after the other. After the time it closes the window like a player does. Ends with the result of the program.
#include <windows.h>
#include <crtdbg.h>

#include <clocale>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {

struct Seen {
    std::wstring kind, title;
    int answer = 0; // the button of a question
};
std::map<HWND, Seen> windows;
HWND game;
std::vector<std::wstring> files; // to be chosen
std::wstring answers;            // to the next questions

std::wstring text_of(HWND window)
{
    std::wstring text(1024, L'\0');
    DWORD_PTR length = 0; // the program may stand still
    SendMessageTimeoutW(window, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()), SMTO_ABORTIFHUNG, 200, &length);
    text.resize(length);
    return text;
}

BOOL CALLBACK look(HWND window, LPARAM process)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner != static_cast<DWORD>(process) || !IsWindowVisible(window))
        return TRUE;
    wchar_t kind[64]{};
    GetClassNameW(window, kind, 64);
    const bool first = !windows.contains(window);
    Seen &seen = windows[window];
    const std::wstring title = text_of(window);
    if (first || title != seen.title) {
        RECT r{};
        GetClientRect(window, &r);
        std::printf("window \"%ls\" of kind %ls, %ld x %ld\n", title.c_str(), kind, r.right, r.bottom);
    }
    seen.kind = kind;
    seen.title = title;
    if (seen.kind == L"ae3_window")
        game = window;
    if (!first && seen.kind == L"#32770") { // once it is ready
        constexpr int file_name = 0x47C; // where Windows asks for a file
        if (const HWND name = GetDlgItem(window, file_name)) {
            const std::wstring file = files.empty() ? L"" : files.front();
            std::printf("  chosen: \"%ls\"\n", file.c_str());
            if (!files.empty())
                files.erase(files.begin());
            SendMessageTimeoutW(name, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(file.c_str()), SMTO_ABORTIFHUNG, 2000, nullptr);
            PostMessageW(window, WM_COMMAND, file.empty() ? IDCANCEL : IDOK, 0);
        } else if (GetDlgItem(window, IDYES)) { // a question
            if (!seen.answer) {
                seen.answer = answers.starts_with(L'n') ? IDNO : IDYES;
                answers.erase(0, 1);
                std::printf("  answer: %s\n", seen.answer == IDNO ? "no" : "yes");
            }
            PostMessageW(window, WM_COMMAND, MAKEWPARAM(seen.answer, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(window, seen.answer)));
        } else {
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }
    if (first && seen.kind == L"#32770" && !GetDlgItem(window, 0x47C)) {
        EnumChildWindows(window, [](HWND child, LPARAM) -> BOOL {
            if (const std::wstring text = text_of(child); text.size() > 5)
                std::printf("  it says: %ls\n", text.c_str());
            return TRUE;
        }, 0);
    }
    return TRUE;
}

} // namespace

int wmain(int count, wchar_t **words)
{
    std::setlocale(LC_CTYPE, ".UTF-8");
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    for ([[maybe_unused]] const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT})
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
    std::vector<std::wstring> actions;
    int i = 2;
    for (; i < count && std::wstring(words[i]) != L"--"; i++)
        if (const std::wstring word = words[i]; word.starts_with(L"choose="))
            files.push_back(word.substr(7));
        else if (word.starts_with(L"answers="))
            answers = word.substr(8);
        else
            actions.push_back(word);
    if (i + 1 >= count) {
        std::puts("hidden_desktop <seconds> [resize] [fullscreen] [minimize] [restore] [mark] [answers=<y or n for each question>] [choose=<file>] -- <command>");
        return 1;
    }
    std::wstring command;
    for (i++; i < count; i++)
        command += (command.empty() ? L"\"" : L" \"") + std::wstring(words[i]) + L"\"";
    const std::wstring name = L"ae3_test_" + std::to_wstring(GetCurrentProcessId());
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) {
        std::puts("no desktop for the test");
        return 1;
    }
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.lpDesktop = const_cast<wchar_t *>(name.c_str());
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = GetStdHandle(STD_INPUT_HANDLE), start.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE), start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION made{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, IDLE_PRIORITY_CLASS, nullptr, nullptr, &start, &made)) {
        std::printf("the program does not start: error %lu\n", GetLastError());
        return 1;
    }
    const double seconds = _wtof(words[1]);
    const ULONGLONG began = GetTickCount64();
    std::size_t done = 0;
    bool closed = false;
    DWORD result = 99;
    while (WaitForSingleObject(made.hProcess, 200) == WAIT_TIMEOUT) {
        const double now = static_cast<double>(GetTickCount64() - began) / 1000;
        EnumDesktopWindows(desktop, look, static_cast<LPARAM>(made.dwProcessId));
        std::fflush(stdout);
        if (game && done < actions.size() && now > seconds * static_cast<double>(done + 1) / static_cast<double>(actions.size() + 1)) {
            const std::wstring &action = actions[done++];
            std::printf("%.1f s: %ls\n", now, action.c_str());
            if (action == L"resize")
                SetWindowPos(game, nullptr, 0, 0, 1700, 1000, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            if (action == L"fullscreen")
                PostMessageW(game, WM_SYSKEYDOWN, VK_RETURN, 1 << 29);
            if (action == L"mark")
                PostMessageW(game, WM_KEYDOWN, VK_F9, 0);
            if (action == L"minimize")
                ShowWindowAsync(game, SW_MINIMIZE);
            if (action == L"restore")
                ShowWindowAsync(game, SW_RESTORE);
        }
        if (now > seconds && !closed && game) {
            std::printf("%.1f s: the window is closed\n", now);
            PostMessageW(game, WM_CLOSE, 0, 0);
            closed = true;
        }
        if (now > seconds + 20) {
            std::puts("the program does not end and is stopped");
            TerminateProcess(made.hProcess, 98);
        }
    }
    GetExitCodeProcess(made.hProcess, &result);
    std::printf("ended with %lu after %.1f s\n", result, static_cast<double>(GetTickCount64() - began) / 1000);
    CloseHandle(made.hThread), CloseHandle(made.hProcess);
    CloseDesktop(desktop);
    return static_cast<int>(result);
}
