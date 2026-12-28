// Real Windows questions, with a controller on a desktop that is never shown.
#include "check.h"
#include "platform/pads.h"
#include "platform/switch2.h"
#include "program/question.h"

#include <windows.h>

#include <atomic>
#include <thread>

namespace {

struct Pad : platform::Controller {
    Pad() : Controller("Test", "dualsense", "usb", "test") {}
    void unplug() { leave(); }
    void hold(unsigned buttons) { publish(platform::Reading(platform::Physical{.buttons = buttons, .right = {}, .left = {}})); }
};

// Nintendo's controller has A on the right and B below, the other way round than an Xbox controller.
struct Pro : platform::Controller {
    static constexpr unsigned b = 4, a = 8; // as its report has them
    explicit Pro(const char *its) : Controller("Pro", "switch2", "usb", its) {}
    void hold(unsigned letter) {
        std::array<std::uint8_t, 64> report{5};
        report[5] = static_cast<std::uint8_t>(letter);
        publish(*platform::switch2::read(report, {}));
    }
};

} // namespace

int main()
{
    using namespace platform::button;
    const auto name = L"ae3_questions_" + std::to_wstring(GetCurrentProcessId());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(desktop && SetThreadDesktop(desktop));
    auto pad = std::make_shared<Pad>();
    std::atomic<unsigned> readings{};
    std::atomic<bool> search_done{};
    platform::Pads pads({.focused = [&] { search_done.wait(false); ++readings; return true; }, .key_down = {}, .search = false});
    pad->hold(0);
    const auto thread = GetCurrentThreadId();
    std::thread player([&] {
        CHECK(SetThreadDesktop(desktop));
        const auto marked = [&] {
            GUITHREADINFO info{};
            info.cbSize = sizeof info;
            if (!GetGUIThreadInfo(thread, &info) || !info.hwndFocus) return 0;
            const int id = GetDlgCtrlID(info.hwndFocus);
            return id == IDCANCEL ? IDOK : id;
        };
        // The window can have a marked button before its controller thread first runs. Wait for actual
        // readings. One can be in progress when the player presses, the next one must see the new state.
        const auto see = [&](int button, unsigned more = 2) {
            const unsigned until = readings + more;
            const auto end = GetTickCount64() + 7000;
            while ((readings < until || marked() != button) && GetTickCount64() < end) Sleep(10);
            CHECK(readings >= until && marked() == button);
        };
        const auto hold = [&](unsigned buttons, int button) { pad->hold(buttons), see(button); };
        const auto message = [&] {
            wchar_t text[400]{};
            GUITHREADINFO info{};
            info.cbSize = sizeof info;
            CHECK(GetGUIThreadInfo(thread, &info));
            CHECK(GetDlgItemTextW(info.hwndActive, 0xffff, text, 400));
            return std::wstring(text);
        };
        const auto has_hint = [&] { return message().find(L"Controller:") != std::wstring::npos; };
        // The question has to appear before the search finishes, without a hint for a controller that might not be there.
        see(IDYES, 0);
        CHECK(!has_hint());
        search_done = true;
        search_done.notify_one();
        see(IDYES);
        CHECK(!has_hint());
        auto first = std::make_shared<Pad>();
        first->hold(0), pads.add(first), see(IDYES);
        CHECK(has_hint());
        first->unplug(), see(IDYES);
        CHECK(!has_hint());
        pads.add(pad);
        hold(0, IDYES);
        CHECK(has_hint());
        hold(right, IDNO);
        hold(left, IDYES);
        hold(cross, IDYES); // still held when the second box opens
        hold(0, IDYES);
        hold(circle, IDOK);
        hold(0, IDOK);
        pad->hold(cross);
        // What the box says fits every controller: the lowest button selects, the right one means No. The first one still holds Cross.
        const auto pro = std::make_shared<Pro>("pro"), late = std::make_shared<Pro>("late");
        pro->hold(0), pads.add(pro), see(IDYES);
        const auto said = message();
        CHECK(said.find(L"Cross (the lowest") != said.npos && said.find(L" A ") == said.npos && said.find(L" B ") == said.npos);
        for (const unsigned letter : {Pro::a, Pro::b}) pro->hold(letter), see(IDYES), pro->hold(0), see(IDYES);
        late->hold(Pro::a), pads.add(late), see(IDYES); // found while the box is open. What it holds is from before the question
        late->hold(0), see(IDYES), late->hold(Pro::a);
    });
    const ae3::Questions questions{[&](const auto &text, bool choice) { return ae3::question_box(text, choice, &pads); }};
    CHECK(questions.ask("First?"));
    CHECK(!questions.ask("Second?"));
    questions.tell("Done.");
    CHECK(!questions.ask("With the right button, A?"));
    CHECK(questions.ask("With the lowest one, B?"));
    CHECK(!questions.ask("With another controller?"));
    player.join();
}
