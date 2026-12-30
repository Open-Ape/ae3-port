// Real Windows questions, with a controller on a desktop that is never shown.
#include "check.h"
#include "platform/pads.h"
#include "platform/polled_controllers.h"
#include "platform/settings.h"
#include "platform/switch2.h"
#include "program/question.h"

#include <windows.h>

#include <atomic>
#include <thread>

namespace {

struct Pad : platform::Controller {
    explicit Pad(const char *kind = "dualsense") : Controller("Test", kind, "usb", "test") {}
    void unplug() { leave(); }
    void hold(unsigned buttons) { publish(platform::Reading(platform::Physical{.buttons = buttons, .right = {}, .left = {}})); }
};

struct Xbox : platform::Controller {
    explicit Xbox(bool steam, const char *slot = "1") : Controller("Xbox", "xbox", "other", slot) { set_made_up(steam, steam); }
    void hold(unsigned buttons, double when) { publish(platform::from_xinput(static_cast<std::uint16_t>(buttons), 0, 0, 0, 0, 0, 0), when); }
};

// Nintendo's controller has A on the right and B below, the other way round than an Xbox controller.
struct Pro : platform::Controller {
    static constexpr unsigned b = 4, a = 8, dpad_right = 4; // buttons in byte 5, directions in byte 7
    explicit Pro(const char *its) : Controller("Pro", "switch2", "usb", its) {}
    void unplug() { leave(); }
    void hold(unsigned letter, unsigned directions = 0, double when = platform::seconds()) {
        std::array<std::uint8_t, 64> report{5};
        report[5] = static_cast<std::uint8_t>(letter);
        report[7] = static_cast<std::uint8_t>(directions);
        publish(*platform::switch2::read(report, {}), when);
    }
};

// Advance the reports once per box poll, regardless of the Windows scheduler.
void paired_reports()
{
    constexpr unsigned xbox_a = 0x1000, xbox_b = 0x2000;
    // The fourth poll reads neutral at 45 ms, then stalls until 60 ms. The
    // Pro's A arrived at 47 ms and is visible only in the fifth snapshot.
    {
        auto pro = std::make_shared<Pro>("stalled");
        auto steam = std::make_shared<Xbox>(true);
        int poll = 0;
        double now = -.015;
        platform::Pads pads({.focused = [&] {
            CHECK(++poll <= 6);
            if (poll == 1) now = 0;
            if (poll == 3) now = .045;
            if (poll == 4) now = .060;
            pro->hold(poll >= 5 ? Pro::a : 0, 0, poll >= 5 ? .047 : 0);
            steam->hold(poll == 2 ? xbox_a : 0, 0);
            return true;
        }, .key_down = {}, .search = false, .clock = [&] { return now; }});
        pads.add(pro), pads.add(steam);
        CHECK(!ae3::question_box("Resume?", true, &pads));
        CHECK(poll == 5);
    }

    for (const int offset : {-2, -1, 0, 1}) {
        for (const bool translated : {false, true}) for (const unsigned letter : {Pro::b, Pro::a}) {
            if (!translated && offset == -2) continue; // only an identified Steam copy waits for the Pro
            auto pro = std::make_shared<Pro>("paired");
            auto xbox = std::make_shared<Xbox>(translated);
            int poll = 0;
            platform::Pads pads({.focused = [&] {
                CHECK(++poll < 12);
                // Opposed reports from two independent pads require release and a fresh Xbox press.
                const auto opposite = letter == Pro::b ? xbox_b : xbox_a;
                pro->hold(poll >= 4 && poll < 7 ? letter : 0, 0, poll * .015);
                xbox->hold((poll >= 4 + offset && poll < 6) || poll == 8 ? opposite : 0, poll * .015);
                return true;
            }, .key_down = {}, .search = false, .clock = [&] { return (poll + 1) * .015; }});
            pads.add(xbox), pads.add(pro);
            CHECK(ae3::question_box("Resume?", true, &pads) == (translated ? letter == Pro::b : letter == Pro::a));
            CHECK(translated ? poll >= 4 && poll <= 5 : poll >= 8);
        }
    }

    // With no way to identify the pair, neither report may answer. Release both
    // and tap B again. A second, idle slot must not shorten the Steam wait.
    for (bool extra_pro : {true, false}) for (bool steam_first : {true, false}) for (const auto letter : {Pro::b, Pro::a}) {
        auto pro = std::make_shared<Pro>("active");
        auto steam = std::make_shared<Xbox>(true);
        int poll = 0;
        platform::Pads pads({.focused = [&] {
            CHECK(++poll < 16);
            const auto when = poll * .015;
            const bool copy = poll >= (steam_first ? 2 : 4) && poll < 7;
            const bool native = poll >= (steam_first ? 4 : 2) && poll < 8;
            steam->hold(copy ? (letter == Pro::b ? xbox_b : xbox_a) : 0, when);
            pro->hold(native ? letter : poll == 9 ? Pro::b : 0, 0, when);
            return true;
        }, .key_down = {}, .search = false, .clock = [&] { return (poll + 1) * .015; }});
        pads.add(steam), pads.add(pro);
        if (extra_pro) {
            auto idle = std::make_shared<Pro>("idle");
            idle->hold(0);
            pads.add(idle);
        } else {
            auto idle = std::make_shared<Xbox>(true, "2");
            idle->hold(0, 0);
            pads.add(idle);
        }
        CHECK(ae3::question_box("Resume?", true, &pads));
        CHECK(poll >= 9);
    }

    // Even a tap before the first neutral sample can have a copy on its way.
    // Neither may answer. With no recent tap the Steam button still works.
    for (const auto letter : {Pro::b, Pro::a}) for (const int pulse : {-1, 0, 1, 2, 3, 4}) {
        auto pro = std::make_shared<Pro>("short");
        auto steam = std::make_shared<Xbox>(true);
        pro->hold(0, 0, -.100);
        if (pulse == -1) pro->hold(letter, 0, -.060), pro->hold(0, 0, -.050);
        int poll = 0;
        platform::Pads pads({.focused = [&] {
            CHECK(++poll < 15);
            const auto when = poll * .015;
            if (poll == pulse) pro->hold(letter, 0, when - .008);
            pro->hold(poll == 10 ? letter : 0, 0, when);
            steam->hold(poll == 3 ? (letter == Pro::b ? xbox_b : xbox_a) : 0, when);
            return true;
        }, .key_down = {}, .search = false, .clock = [&] { return (poll + 1) * .015; }});
        pads.add(steam), pads.add(pro);
        CHECK(ae3::question_box("Resume?", true, &pads) == (pulse > 0 ? letter == Pro::b : letter == Pro::a));
        CHECK(pulse > 0 ? poll >= 10 : poll == 7);
    }

    // An initial held press has no fresh timestamp. Its copy follows a neutral poll.
    for (bool late_slot : {true, false}) for (const auto letter : {Pro::b, Pro::a}) {
        auto pro = std::make_shared<Pro>("held");
        auto xbox = std::make_shared<Xbox>(true);
        int poll = 0;
        platform::Pads pads({.focused = [&] {
            CHECK(++poll < 14);
            const double when = poll * .015;
            pro->hold(poll == 1 || poll == 10 ? letter : 0, 0, when);
            if (!late_slot || poll > 1) xbox->hold(poll == 3 ? (letter == Pro::b ? xbox_b : xbox_a) : 0, when);
            return true;
        }, .key_down = {}, .search = false, .clock = [&] {
            // Delay either the neutral sample or the copy stamped 30 ms after opening.
            return (poll + 1) * .015 + (poll + 1 >= (late_slot ? 2 : 3) ? .060 : 0);
        }});
        pads.add(pro), pads.add(xbox);
        CHECK(ae3::question_box("Resume?", true, &pads) == (letter == Pro::b));
        CHECK(poll >= 10);
    }

    // Connect already held, release, then try a chord. Neither a partial release nor a
    // lone Steam report just before focus is lost may answer. Move to No and confirm with B.
    auto pro = std::make_shared<Pro>("late");
    auto steam = std::make_shared<Xbox>(true);
    int poll = 0;
    platform::Pads pads({.focused = [&] {
        CHECK(++poll < 18);
        const auto when = poll * .015;
        switch (poll) {
        case 1: break;
        case 2: pro->hold(Pro::a, 0, when), steam->hold(xbox_a, when); break;
        case 4: pro->hold(Pro::a | Pro::b, 0, when); break;
        case 5: pro->hold(Pro::b, 0, when); break;
        case 7: steam->hold(xbox_b, when); break;
        case 8: return false;
        case 10: pro->hold(0, Pro::dpad_right, when); break;
        case 13: steam->hold(xbox_b, when); break;
        case 14: pro->hold(Pro::b, 0, when); break;
        default: pro->hold(0, 0, when), steam->hold(0, when);
        }
        return true;
    }, .key_down = {}, .search = false, .clock = [&] { return (poll + 1) * .015; }});
    pads.add(pro), pads.add(steam);
    CHECK(!ae3::question_box("Resume?", true, &pads));
    CHECK(poll == 14);
}

struct Labels { const char *model; const wchar_t *bottom, *side; };
constexpr Labels others[]{{"xbox", L"A (bottom)", L"B (right)"}, {"dualshock4", L"Cross (bottom)", L"Circle (right)"},
                          {"other", L"Bottom face button", L"Right face button"}};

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
    platform::Settings settings;
    settings.controller[platform::Action::cross] = circle;
    settings.controller[platform::Action::circle] = cross;
    platform::Pads pads({.focused = [&] { search_done.wait(false); ++readings; return true; }, .key_down = {}, .search = false, .settings = &settings});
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
        // Two consecutive questions can both highlight Yes. The final polls of the old
        // box must not count as readings of the new one, especially with a paired pad.
        const auto answer = [&](auto press, int button) {
            const auto active = [&] {
                GUITHREADINFO info{};
                info.cbSize = sizeof info;
                return GetGUIThreadInfo(thread, &info) ? info.hwndActive : nullptr;
            };
            const HWND old = active();
            CHECK(old);
            press();
            const auto end = GetTickCount64() + 7000;
            HWND next = nullptr;
            do {
                Sleep(10);
                next = active();
            } while ((!next || next == old) && GetTickCount64() < end);
            CHECK(next && next != old);
            see(button);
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
        const auto names = [&](std::wstring bottom, std::wstring side) {
            const auto text = message();
            CHECK(text.find(bottom + L" confirms") != text.npos && text.find(side + L" answers No") != text.npos);
        };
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
        names(L"Cross (bottom)", L"Circle (right)");
        hold(right, IDNO);
        hold(left, IDYES);
        answer([&] { pad->hold(cross); }, IDYES); // still held when the second box opens
        hold(0, IDYES);
        answer([&] { pad->hold(circle); }, IDOK);
        hold(0, IDOK);
        answer([&] { pad->hold(cross); }, IDYES);
        // Different letters on the same buttons. With both pads present only their positions are safe to name.
        const auto pro = std::make_shared<Pro>("pro"), late = std::make_shared<Pro>("late");
        pro->hold(0), pads.add(pro), see(IDYES);
        const auto said = message();
        CHECK(said.find(L"Cross") == said.npos && said.find(L" A ") == said.npos && said.find(L" B ") == said.npos);
        names(L"Bottom face button", L"Right face button");
        pad->unplug(), see(IDYES);
        names(L"B (bottom)", L"A (right)");
        for (const unsigned letter : {Pro::a, Pro::b}) {
            answer([&] { pro->hold(letter); }, IDYES);
            pro->hold(0), see(IDYES);
        }
        // B confirms the highlighted choice. A button held into the next question cannot discard progress.
        pro->hold(0, Pro::dpad_right), see(IDNO);
        answer([&] { pro->hold(Pro::b); }, IDYES);
        pro->hold(0), see(IDYES);
        late->hold(Pro::a), pads.add(late), see(IDYES); // found while the box is open. What it holds is from before the question
        late->hold(0), see(IDYES);
        answer([&] { late->hold(Pro::a); }, IDYES);
        late->unplug(), pro->unplug();
        for (std::size_t i = 0; i < std::size(others); ++i) {
            const auto &labels = others[i];
            auto next = std::make_shared<Pad>(labels.model);
            next->hold(0), pads.add(next), see(IDYES);
            names(labels.bottom, labels.side);
            answer([&] { next->hold(cross); }, IDYES);
            next->hold(0), see(IDYES);
            answer([&] { next->hold(circle); }, i + 1 == std::size(others) ? IDOK : IDYES);
            next->unplug();
        }
        auto last = std::make_shared<Pro>("last");
        last->hold(0), pads.add(last), see(IDOK);
        CHECK(message().find(L"B (bottom)") != std::wstring::npos);
        last->hold(Pro::b);
    });
    const ae3::Questions questions{[&](const auto &text, bool choice) { return ae3::question_box(text, choice, &pads); }};
    CHECK(questions.ask("First?"));
    CHECK(!questions.ask("Second?"));
    questions.tell("Done.");
    constexpr auto resume = "The game stopped last time. Do you want to go on from there?";
    CHECK(!questions.ask(resume)); // Switch 2 Pro A
    CHECK(questions.ask(resume));  // Switch 2 Pro B
    CHECK(!questions.ask(resume)); // Right on the D-pad, then B
    CHECK(!questions.ask("With another controller?"));
    for (std::size_t i = 0; i < std::size(others); ++i) {
        CHECK(questions.ask(resume));
        CHECK(!questions.ask(resume));
    }
    questions.tell("Done.");
    player.join();
    paired_reports();
}
