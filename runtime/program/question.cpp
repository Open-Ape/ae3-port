#include "question.h"

#include "platform/pads.h"
#include "version.h"

#include <windows.h>

#include <thread>

namespace ae3 {
namespace {

// The box still handles the keyboard and mouse. Send only to its own buttons, never to another program.
void answer(std::stop_token stop, DWORD thread, bool choice, platform::Pads *pads, const wchar_t *plain, const wchar_t *with_hint)
{
    using namespace platform::button;
    try {
        SetThreadDesktop(GetThreadDesktop(thread));
        std::optional<platform::Pads> own;
        if (!pads) pads = &own.emplace(platform::Pads::Options{});
        std::map<std::string, std::uint32_t> held;
        std::optional<bool> shown; // replace the reserved space as soon as the first reading comes in
        while (!stop.stop_requested()) {
            Sleep(15);
            GUITHREADINFO info{};
            info.cbSize = sizeof info;
            if (!GetGUIThreadInfo(thread, &info) || !info.hwndFocus) continue;
            const HWND box = info.hwndActive;
            const int marked = GetDlgCtrlID(info.hwndFocus);
            // Windows can give the only button of an OK box the ID of Cancel.
            const bool button = choice ? marked == IDYES || marked == IDNO : marked == IDOK || marked == IDCANCEL;
            if (!button || GetDlgItem(box, marked) != info.hwndFocus) continue;
            const auto now = pads->buttons_for_box();
            // Do not wait for a search before showing the question. Keep the selection when a controller comes or goes.
            const bool connected = !now.empty();
            if (shown != connected && !stop.stop_requested()) {
                const HWND label = GetDlgItem(box, 0xffff);
                const auto text = reinterpret_cast<LPARAM>(connected ? with_hint : plain);
                if (label && SendMessageTimeoutW(label, WM_SETTEXT, 0, text, SMTO_ABORTIFHUNG, 30, nullptr))
                    shown = connected;
            }
            std::uint32_t down = 0;
            for (const auto &[id, buttons] : now)
                if (const auto before = held.find(id); before != held.end()) // a press from before the question cannot answer it
                    down |= buttons & ~before->second;
            held = now;
            if (stop.stop_requested()) continue;
            if (down & (circle | cross)) {
                const auto take = choice && (down & circle) ? IDNO : marked;
                PostMessageW(box, WM_COMMAND, MAKEWPARAM(take, BN_CLICKED), reinterpret_cast<LPARAM>(GetDlgItem(box, take)));
                return;
            }
            if (choice && (down & (left | right))) {
                const HWND button_to_mark = GetDlgItem(box, down & left ? IDYES : IDNO);
                PostMessageW(box, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(button_to_mark), TRUE);
            }
        }
    } catch (const std::exception &) {
        // A failure to read controllers must not hide the reason why the game stopped.
    }
}

} // namespace

bool question_box(const std::string &text, bool choice, platform::Pads *pads)
{
    std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()));
    const std::wstring title = L"Ape Escape 3 (ae3-port " + std::wstring(version.begin(), version.end()) + L")";
    std::wstring with_hint = wide, first = wide;
    std::jthread controller;
    try {
        // By their places: A is the lowest button on an Xbox controller, and the right one on Nintendo's.
        with_hint += choice ? L"\n\nController: Left or Right to choose, Cross (the lowest of the four buttons) to select, Circle (the right one) for No."
                            : L"\n\nController: Cross (the lowest of the four buttons) to close.";
        // Windows sizes a message box only once. Reserve the words' places with figure spaces while the search runs.
        for (const wchar_t c : std::wstring_view(with_hint).substr(wide.size()))
            first += c == L' ' || c == L'\n' ? c : L'\u2007';
        controller = std::jthread(answer, GetCurrentThreadId(), choice, pads, wide.c_str(), with_hint.c_str());
    } catch (const std::system_error &) {
        // The keyboard and mouse still work.
    }
    const UINT kind = choice ? MB_YESNO | MB_ICONQUESTION : MB_OK | MB_ICONINFORMATION;
    return MessageBoxW(nullptr, controller.joinable() ? first.c_str() : wide.c_str(), title.c_str(), kind | MB_SETFOREGROUND | MB_TOPMOST) == IDYES;
}

const Questions questions{[](const std::string &text, bool choice) { return question_box(text, choice, nullptr); }};

} // namespace ae3
