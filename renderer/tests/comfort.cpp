// No window or graphics card needed.
#include "check.h"
#include "window/look.h"
#include "window/overlay.h"
#include "window/pacer.h"
#include <cmath>

static void between() {
    using Rate = renderer::ExtraRate;
    CHECK(Rate::budget(1.0 / 239, 240) == 4);
    CHECK(Rate::budget(1.0 / 240, 120) == 2);
    CHECK(Rate::budget(1.0 / 240, 90) == 1);
    CHECK(Rate::budget(1.0 / 180, 0) == 3);
    CHECK(Rate::budget(1.0 / 60, 240) == 1);
    CHECK(Rate::budget(0, 0) == 1);
    renderer::ExtraPause rest;
    CHECK(!rest.miss(11, false));
    CHECK(!rest.miss(110, false)); // separate delays while loading
    CHECK(rest.miss(112, false));
    CHECK(!rest.ready(113) && rest.ready(172));
    CHECK(rest.miss(180, true)); // more than half the pictures missed
    CHECK(!rest.ready(299) && rest.ready(300));
    for (unsigned i = 300; i < 3000; i += 480) {
        CHECK(rest.miss(i, true));
        CHECK(rest.ready(i + 480));
    }
    CHECK(!rest.miss(6000, false) && rest.miss(6001, false) && rest.ready(6061));
    // Same button arriving immediately before every refresh, with and without
    // extra pictures. The first true presentation must be on the same slot.
    for (unsigned hz : {50, 60, 75, 90, 100, 120, 144, 165, 180, 240})
        for (unsigned limit : {0, 60, 90, 120, 144, 165, 180, 240}) {
            renderer::Pacer plain, fast;
            unsigned seen = 0, fields = 0;
            const double refresh = 1.0 / hz;
            for (unsigned i = 0; i < hz * 60; ++i) {
                const auto time = i * refresh;
                const unsigned due = fast.due(time, refresh);
                CHECK(plain.due(time, refresh) == due);
                if (!due) continue;
                ++fields;
                const auto plan = fast.pictures(time, refresh, limit);
                CHECK(plan.count >= 1 && plan.count <= plan.slots);
                CHECK(plan.share(0) == 0 && plan.slot(0) == 0);
                for (unsigned j = 1; j < plan.count; ++j) {
                    CHECK(plan.slot(j) > plan.slot(j-1) && plan.slot(j) < plan.slots);
                    CHECK(plan.share(j) > plan.share(j-1) && plan.share(j) < 1);
                    CHECK(plan.share(j) == static_cast<float>(plan.slot(j)) / plan.slots);
                    CHECK(plan.slot(j) * refresh < renderer::Pacer::field);
                }
                if (hz <= 60 || limit == 60) CHECK(plan.count == 1);
                seen += plan.count;
            }
            const auto expected = hz <= 60 || limit == 60 ? fields : 60 * (limit ? std::min(limit, hz) : hz);
            CHECK(std::abs(double(seen) - expected) <= 5);
        }
    renderer::Pacer moving;
    double time = 0;
    for (unsigned hz : {60, 240, 75, 144, 90, 60, 180}) {
        unsigned seen = 0;
        for (unsigned i = 0; i < hz * 10; ++i, time += 1.0/hz)
            if (moving.due(time, 1.0/hz)) seen += moving.pictures(time, 1.0/hz, 0).count;
        CHECK(std::abs(double(seen) - 10 * hz) <= 6);
    }
}

static void slower_pc() {
    renderer::ExtraRate rate;
    for (unsigned i = 1; i <= 150; ++i) {
        renderer::Pacer::Pictures plan{4, 4};
        rate.limit(plan, i);
        if (i <= 6) {
            CHECK(plan.count == 4);
            rate.shown(i, plan.count, 1 + i % 2);
        } else if (i < 126) {
            CHECK(plan.count == 2 && plan.share(1) == 0.5f);
            rate.shown(i, plan.count, 1);
        } else {
            CHECK(plan.count == 4);
            rate.shown(i, plan.count, 3);
        }
    }
    for (unsigned i = 151; i <= 600; ++i) {
        const unsigned slots = i % 79 ? 4u : 3u;
        renderer::Pacer::Pictures plan{slots, slots};
        rate.limit(plan, i);
        CHECK(plan.count == slots);
        rate.shown(i, plan.count, slots - 1 - (i % 15 == 0));
    }
}

int main() {
    between();
    slower_pc();
    using renderer::Look;
    CHECK(Look{}.usual());
    CHECK(!Look{.brightness = 101}.usual());
    CHECK(!Look{.contrast = 99}.usual());
    CHECK(!Look{.colour = 0}.usual());
    for (const auto name : {"soft", "lines", "curved"})
        CHECK(!Look{.television = renderer::television_look(name)}.usual());
    CHECK(renderer::television_look("lines") == Look::Television::lines);
    CHECK(renderer::television_look("unknown") == Look::Television::none);

    renderer::Overlay overlay;
    CHECK(overlay.empty());
    overlay.plates.push_back({{0, 0, 10, 10}, 0x000000ff});
    CHECK(!overlay.empty());
    overlay.plates.clear();
    overlay.text.push_back({"Test", 1, 1, 10, 0xffffffff, 50, 10});
    CHECK(!overlay.empty());

    for (const auto percent : {25u, 50u, 75u, 100u, 200u, 400u}) {
        renderer::Pacer pacer(1.0 / 50);
        pacer.set_speed(percent);
        unsigned fields = 0;
        for (int i = 0; i < 200; ++i) fields += pacer.due(i / 50.0, 1.0 / 50);
        CHECK(fields + 4 >= 2 * percent && fields <= 2 * percent + 1);
    }
}
