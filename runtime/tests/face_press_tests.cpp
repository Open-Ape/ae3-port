#include "check.h"
#include "program/face_press.h"

namespace {

using namespace platform::button;

// Publish independently of the UI clock. A release must not change a down's timestamp.
struct Pad : platform::Controller {
    explicit Pad(const char* kind, bool steam = false) : Controller("Test", kind, "usb", "1")
    {
        set_made_up(steam, steam);
        report(0, .9);
    }
    void report(unsigned buttons, double when) { publish(platform::Reading(platform::Physical{buttons, {}, {}}), when); }
    void sample(ae3::FacePress& face) const
    {
        const auto state = latest();
        face.see(id, model, from_steam(), state.reading.now.buttons, state.faces);
    }
};

struct Poll {
    const Pad& first;
    const Pad& second;
    ae3::FacePress face{};

    unsigned operator()(double now)
    {
        face.begin(now);
        first.sample(face), second.sample(face);
        return face.take();
    }
};

void between_holds(unsigned physical, unsigned copy)
{
    Pad pro("switch2"), steam("xbox", true);
    Poll poll{pro, steam};
    CHECK(poll(.9) == 0);
    pro.report(physical, 1);
    CHECK(poll(1) == 0);
    CHECK(poll(1.010) == physical);
    pro.report(0, 1.090);
    pro.report(physical, 1.100); // the UI never saw neutral, but this is a second tap
    CHECK(poll(1.110) == 0);
    pro.report(0, 1.115);
    CHECK(poll(1.120) == physical);
    steam.report(copy, 1.135);
    CHECK(poll(1.140) == 0);
    steam.report(0, 1.145);
    CHECK(poll(1.200) == 0);
}

void same_position(unsigned button)
{
    for (bool native_first : {false, true}) for (bool translated : {false, true}) {
        Pad sony("dualshock4"), xbox("xbox", translated);
        Poll poll{xbox, sony};
        auto& first = native_first ? sony : xbox;
        auto& second = native_first ? xbox : sony;
        CHECK(poll(.9) == 0);
        first.report(button, 1);
        CHECK(poll(1) == 0);
        first.report(0, 1.010);
        CHECK(poll(1.015) == button);
        second.report(button, 1.030);
        CHECK(poll(1.070) == 0); // a timely copy, read after a stall
        second.report(0, 1.075);
        CHECK(poll(1.080) == (translated ? 0u : button));
        second.report(button, 1.090);
        CHECK(poll(1.090) == 0);
        second.report(0, 1.095);
        CHECK(poll(1.100) == button);
    }
}

struct Pair {
    ae3::FacePress face;
    std::string live;

    Pair() { CHECK(poll(.9, 0, 0) == 0); }

    unsigned poll(double now, unsigned pro, unsigned steam, double steam_time = 1)
    {
        face.begin(now);
        face.see("pro", "switch2", false, pro, {{now}, {now}});
        face.see("steam", "xbox", true, steam, {{steam_time}, {steam_time}});
        return face.take(&live);
    }
};

void translated(unsigned physical, unsigned copy)
{
    Pair pair;
    CHECK(pair.poll(.985, 0, 0) == 0);
    CHECK(pair.poll(1, 0, copy) == 0);
    CHECK(pair.poll(1.015, 0, copy) == 0);
    CHECK(pair.poll(1.030, physical, copy) == physical);
    CHECK(pair.live == "pro");
    CHECK(pair.poll(1.1, physical, copy) == 0);
    CHECK(pair.poll(1.2, 0, copy) == 0);
    CHECK(pair.poll(1.3, 0, 0) == 0);

    Pair tap;
    CHECK(tap.poll(1, 0, copy) == 0);
    for (int ms = 0; ms < 50; ++ms) CHECK(tap.poll(1 + ms * .001, 0, 0) == 0);
    CHECK(tap.poll(1.050, physical, 0) == physical);
    CHECK(tap.live == "pro");

    Pair stale;
    CHECK(stale.poll(1, 0, copy) == 0);
    CHECK(stale.poll(1.051, physical, copy) == 0);
    CHECK(stale.poll(1.060, physical, 0) == 0);
    CHECK(stale.poll(1.070, 0, 0) == 0);
    CHECK(stale.poll(1.080, physical, 0) == 0);
    CHECK(stale.poll(1.090, 0, 0) == physical);
}

void late_copy(unsigned physical, unsigned copy)
{
    Pair pair;
    CHECK(pair.poll(1, physical, 0) == 0);
    CHECK(pair.poll(1.015, 0, 0) == physical);
    CHECK(pair.poll(1.030, 0, copy, 1.030) == 0);
    CHECK(pair.poll(1.045, 0, 0) == 0);
    CHECK(pair.poll(1.100, 0, 0) == 0);

    Pair gap;
    CHECK(gap.poll(1, physical, 0) == 0);
    CHECK(gap.poll(1.010, 0, 0) == physical);
    CHECK(gap.poll(1.020, 0, 0, -1e9) == 0); // idle Steam has no press timestamp yet
    CHECK(gap.poll(1.030, 0, copy, 1.030) == 0);
    CHECK(gap.poll(1.100, 0, copy, 1.030) == 0);
    CHECK(gap.poll(1.110, 0, 0) == 0);

    Pair fresh;
    CHECK(fresh.poll(1, physical, 0) == 0);
    CHECK(fresh.poll(1.015, 0, 0) == physical);
    CHECK(fresh.poll(1.030, copy, copy, 1.030) == 0);
    CHECK(fresh.poll(1.040, 0, copy, 1.030) == copy);
    CHECK(fresh.live == "pro");
    CHECK(fresh.poll(1.100, 0, copy, 1.030) == 0);
    CHECK(fresh.poll(1.110, 0, 0) == 0);
    CHECK(fresh.poll(1.120, 0, copy, 1.120) == 0);
    CHECK(fresh.poll(1.200, 0, 0) == copy);
}

void lone(unsigned button)
{
    for (const auto held : {0u, button}) {
        Pair pair;
        CHECK(pair.poll(1, 0, button) == 0);
        for (int ms = 5; ms < 50; ms += 5) CHECK(pair.poll(1 + ms * .001, 0, held) == 0);
        CHECK(pair.poll(1.050, 0, held) == button);
        CHECK(pair.live == "steam");
        CHECK(pair.poll(1.100, 0, held) == 0);
        CHECK(pair.poll(1.200, 0, 0) == 0);
    }
    for (const bool steam : {false, true}) {
        ae3::FacePress xbox;
        xbox.begin(.9);
        xbox.see("xbox", "xbox", steam, 0, {});
        CHECK(xbox.take() == 0);
        xbox.begin(1);
        xbox.see("xbox", "xbox", steam, button, {{1}, {1}});
        CHECK(xbox.take() == button);
    }
}

void discarded(unsigned physical, unsigned translated)
{
    for (bool native_first : {true, false}) for (bool connected_held : {true, false}) {
        Pair pair;
        const auto pro = native_first ? physical : 0u, steam = native_first ? 0u : translated;
        if (connected_held) pair.face.open(0);
        CHECK(pair.poll(1, pro, steam) == 0);
        if (!connected_held) pair.face.reset(pro | steam); // move to another row
        CHECK(pair.poll(1.015, 0, 0) == 0);
        for (const double now : {1.030, 1.040, 1.100})
            CHECK(pair.poll(now, native_first ? 0 : physical, native_first ? translated : 0, 1.030) == 0);
        CHECK(pair.poll(1.110, 0, 0) == 0);
        CHECK(pair.poll(1.120, physical, 0) == 0);
        CHECK(pair.poll(1.130, 0, 0) == physical);
        CHECK(pair.poll(1.200, 0, translated, 1.200) == 0);
        CHECK(pair.poll(1.260, 0, 0) == translated);
    }
}

void fresh_after_cancel(unsigned physical, unsigned translated)
{
    Pair pair;
    CHECK(pair.poll(1, physical, 0) == 0);
    pair.face.reset(physical);
    CHECK(pair.poll(1.010, 0, 0) == 0);
    CHECK(pair.poll(1.020, physical, 0) == 0); // the same native source is not its copy
    CHECK(pair.poll(1.030, 0, 0) == physical);

    Pair lingering;
    CHECK(lingering.poll(1, physical, 0) == 0);
    lingering.face.reset(physical);
    CHECK(lingering.poll(1.010, 0, translated, 1.010) == 0);
    CHECK(lingering.poll(1.020, physical, translated, 1.010) == 0);
    CHECK(lingering.poll(1.030, 0, translated, 1.010) == physical);

    // A delayed poll can see a timely copy after the cancellation window.
    Pair delayed;
    CHECK(delayed.poll(1.120, physical, 0) == 0);
    delayed.face.reset(physical);
    CHECK(delayed.poll(1.150, 0, 0) == 0);
    CHECK(delayed.poll(1.175, 0, translated, 1.160) == 0);
    CHECK(delayed.poll(1.240, 0, 0) == 0);

    Pair expired;
    CHECK(expired.poll(1, 0, translated) == 0);
    CHECK(expired.poll(1.030, 0, 0) == 0);
    expired.face.reset(0);
    CHECK(expired.poll(1.051, physical, 0) == 0); // cancellation did not restart the clock
    CHECK(expired.poll(1.061, 0, 0) == physical);
    expired.face.begin(1.19);
    expired.face.see("xbox", "xbox", false, 0, {});
    CHECK(expired.face.take() == 0);
    expired.face.begin(1.2);
    expired.face.see("xbox", "xbox", false, translated, {{1.2}, {1.2}});
    CHECK(expired.face.take() == translated);
}

void canceled_hold(unsigned physical, unsigned translated)
{
    for (const auto delay : {.049, .055, .100}) {
        Pad pro("switch2"), steam("xbox", true);
        Poll poll{pro, steam};
        CHECK(poll(.9) == 0);
        pro.report(physical, 1);
        CHECK(poll(1) == 0);
        poll.face.reset(physical);
        for (int ms = 10; ms * .001 < delay; ms += 10) CHECK(poll(1 + ms * .001) == 0);
        steam.report(translated, 1 + delay);
        CHECK(poll(1 + delay) == 0);
        CHECK(poll(1.160) == 0);
        steam.report(0, 1.165);
        CHECK(poll(1.170) == 0);
        steam.report(translated, 1.180); // the native button is still held
        CHECK(poll(1.180) == 0);
        CHECK(poll(1.240) == 0);
        steam.report(0, 1.245), pro.report(0, 1.245);
        CHECK(poll(1.250) == 0);
        pro.report(physical, 1.260);
        CHECK(poll(1.260) == 0);
        CHECK(poll(1.270) == physical);
    }
}

void quick_taps(unsigned physical, unsigned translated)
{
    // The second physical tap starts while the first copy is down, or while its
    // release and the second edge are still in flight. Neither should be lost.
    for (bool native_first : {true, false}) for (int gap : {1, 2, 3, 5, 7}) for (int lag : {1, 2, 3, 4}) {
        for (bool reverse : {true, false}) for (bool cancel : {true, false}) {
            const auto next = reverse ? translated : physical;
            const int second = 6 + gap;
            const auto button = [&](int t) {
                if (t >= 0 && t < 6) return physical;
                return t >= second && t < second + 3 ? next : 0u;
            };
            Pair pair;
            int count = 0;
            double when = -1e9;
            for (int t = -1; t <= second + 14; ++t) {
                const int copy = native_first ? t - lag : t;
                if (!copy || copy == second) when = 1 + .01 * t;
                const auto pro = button(native_first ? t : t - lag);
                const auto steam = button(copy) ? ae3::FacePress::buttons ^ button(copy) : 0u;
                const auto result = pair.poll(1 + .01 * t, pro, steam, when);
                if (cancel && t == second) pair.face.reset(pro | steam);
                if (!result) continue;
                CHECK(result == (count ? next : physical));
                if (!count++) pair.face.reset(pro | steam);
            }
            CHECK(count == (cancel ? 1 : 2));
        }
    }
}

void late_connection(unsigned physical, unsigned translated)
{
    for (bool native_first : {true, false}) {
        Pair pair;
        pair.face.open(0);
        pair.face.begin(1);
        if (native_first) pair.face.see("pro", "switch2", false, physical, {});
        else pair.face.see("steam", "xbox", true, translated, {});
        CHECK(pair.face.take() == 0);
        CHECK(pair.poll(1.015, 0, 0) == 0);
        CHECK(pair.poll(1.030, native_first ? 0 : physical, native_first ? translated : 0, 1.030) == 0);
        CHECK(pair.poll(1.045, 0, 0) == 0);
        CHECK(pair.poll(1.110, 0, 0) == 0);
    }
}

void held_on_open(unsigned physical, unsigned translated)
{
    for (bool native_first : {true, false}) for (bool delay_release : {true, false}) {
        Pair pair;
        pair.face.open(0);
        pair.face.begin(1);
        if (native_first) pair.face.see("pro", "switch2", false, physical, {});
        else pair.face.see("steam", "xbox", true, translated, {});
        CHECK(pair.face.take() == 0);
        CHECK(pair.poll(delay_release ? 1.075 : 1.015, 0, 0) == 0);
        pair.face.begin(1.090); // the second report came on time, the poll did not
        pair.face.see("pro", "switch2", false, native_first ? 0 : physical, {{1.030}, {1.030}});
        pair.face.see("steam", "xbox", true, native_first ? translated : 0, {{1.030}, {1.030}});
        CHECK(pair.face.take() == 0);
        CHECK(pair.poll(1.110, 0, 0) == 0);
        CHECK(pair.poll(1.160, 0, 0) == 0);
        CHECK(pair.poll(1.180, physical, 0) == 0);
        CHECK(pair.poll(1.190, 0, 0) == physical);
    }
}

void disconnected(unsigned button)
{
    for (const auto absent : {"pro", "steam", "both", "replaced"}) {
        Pair pair;
        CHECK(pair.poll(1, 0, button) == 0);
        const std::string lost = absent;
        pair.face.begin(1.01);
        if (lost == "steam") pair.face.see("pro", "switch2", false, 0, {});
        if (lost == "replaced") pair.face.see("other", "switch2", false, 0, {});
        if (lost == "pro" || lost == "replaced") pair.face.see("steam", "xbox", true, 0, {});
        CHECK(pair.face.take() == 0);
        CHECK(pair.poll(1.1, 0, 0) == 0);
    }
}

} // namespace

int main()
{
    for (const auto physical : {cross, circle}) {
        between_holds(physical, physical == cross ? circle : cross);
        same_position(physical);
        translated(physical, physical == cross ? circle : cross);
        late_copy(physical, physical == cross ? circle : cross);
        late_copy(physical, physical);
        lone(physical);
        discarded(physical, physical == cross ? circle : cross);
        discarded(physical, physical);
        fresh_after_cancel(physical, physical == cross ? circle : cross);
        canceled_hold(physical, physical == cross ? circle : cross);
        held_on_open(physical, physical == cross ? circle : cross);
        disconnected(physical);
        quick_taps(physical, physical == cross ? circle : cross);
        late_connection(physical, physical == cross ? circle : cross);
    }
}
