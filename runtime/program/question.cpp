#include "question.h"

#include "face_buttons.h"
#include "face_press.h"
#include "platform/pads.h"
#include "version.h"

#include <windows.h>

#include <thread>
#include <utility>

namespace ae3 {
namespace {

std::wstring hint(bool choice, FaceButtons names)
{
    if (names.bottom.empty()) return {};
    const auto button = [&](std::string_view name, const wchar_t *place) {
        std::wstring label(name.begin(), name.end());
        return label + (names == positions ? L" button" : place);
    };
    const auto bottom = button(names.bottom, L" (bottom)");
    if (!choice) return L"\n\nController: " + bottom + L" closes this message.";
    return L"\n\nController: Choose with left or right on the D-pad.\n" + bottom +
           L" confirms your choice. " + button(names.right, L" (right)") + L" answers No.";
}

// The box still handles the keyboard and mouse. Send only to its own buttons, never to another program.
void answer(std::stop_token stop, DWORD thread, bool choice, platform::Pads *pads, const wchar_t *plain)
{
    using namespace platform::button;
    try {
        SetThreadDesktop(GetThreadDesktop(thread));
        std::optional<platform::Pads> own;
        if (!pads) pads = &own.emplace(platform::Pads::Options{});
        platform::Pads::BoxInput held;
        FacePress face;
        HWND previous = nullptr;
        std::optional<FaceButtons> shown; // replace the reserved space as soon as the first reading comes in
        std::wstring message;
        while (!stop.stop_requested()) {
            Sleep(15);
            GUITHREADINFO info{};
            info.cbSize = sizeof info;
            if (!GetGUIThreadInfo(thread, &info) || !info.hwndFocus) {
                held.clear();
                face.open(0);
                continue;
            }
            const HWND box = info.hwndActive;
            const int marked = GetDlgCtrlID(info.hwndFocus);
            // Windows can give the only button of an OK box the ID of Cancel.
            const bool button = choice ? marked == IDYES || marked == IDNO : marked == IDOK || marked == IDCANCEL;
            if (!button || GetDlgItem(box, marked) != info.hwndFocus) {
                held.clear();
                face.open(0);
                continue;
            }
            if (face.waiting() && previous != info.hwndFocus) face.reset(FacePress::buttons);
            previous = info.hwndFocus;
            // A stall during the read cannot expire a press against an older snapshot.
            face.begin(pads->now());
            auto now = pads->buttons_for_box();
            std::uint32_t down = 0;
            FaceButtons names{};
            for (const auto &[id, pad] : now) {
                // A letter can mean opposite answers on two connected controllers. Positions always agree.
                const auto faces = face_buttons(pad.model);
                if (names.bottom.empty()) names = faces;
                else if (names != faces) names = positions;
                const auto before = held.find(id);
                face.see(id, pad.model, pad.steam, pad.held & FacePress::buttons, pad.faces);
                if (before != held.end()) down |= pad.held & ~before->second.held & (left | right);
            }
            const auto press = face.take();
            if (!down) down = press;
            else if (face.waiting()) face.reset(FacePress::buttons); // never apply a deferred press to a different choice
            held = std::move(now);
            // Keep the selection when a controller comes or goes.
            if (shown != names && !stop.stop_requested()) {
                const HWND label = GetDlgItem(box, 0xffff);
                message = plain + hint(choice, names);
                const auto text = reinterpret_cast<LPARAM>(message.c_str());
                if (label && SendMessageTimeoutW(label, WM_SETTEXT, 0, text, SMTO_ABORTIFHUNG, 30, nullptr))
                    shown = names;
            }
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
    std::wstring first = wide;
    std::jthread controller;
    try {
        // Windows sizes a message box only once. Reserve the longest hint while the search runs.
        for (const wchar_t c : hint(choice, positions))
            first += c == L' ' || c == L'\n' ? c : L'\u2007';
        controller = std::jthread(answer, GetCurrentThreadId(), choice, pads, wide.c_str());
    } catch (const std::system_error &) {
        // The keyboard and mouse still work.
    }
    const UINT kind = choice ? MB_YESNO | MB_ICONQUESTION : MB_OK | MB_ICONINFORMATION;
    return MessageBoxW(nullptr, controller.joinable() ? first.c_str() : wide.c_str(), title.c_str(), kind | MB_SETFOREGROUND | MB_TOPMOST) == IDYES;
}

const Questions questions{[](const std::string &text, bool choice) { return question_box(text, choice, nullptr); }};

} // namespace ae3
