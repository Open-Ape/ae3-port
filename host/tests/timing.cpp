#include "check.hpp"
#include "openape/ntsc_time.hpp"
#include "openape/timing.hpp"

#include <chrono>
#include <future>
#include <iostream>

int main() try {
    using namespace openape;
    using namespace std::chrono_literals;
    // The first field starts 2,460,057.6 bus ticks after the origin.
    CHECK(NtscTime(2'460'057).field() == 0);
    CHECK(NtscTime(2'460'058).field() == 1);
    CHECK(NtscTime(0).next_vblank_end() == 2'670'920);
    CHECK(NtscTime(2'460'058).next_vblank_end() == 5'130'978);
    // Retain the fractional phase across frames, even past a 32-bit counter.
    CHECK(NtscTime(0, 5).bus_ticks() == 24'600'576);
    CHECK(NtscTime(0, 30'000).bus_ticks() == 147'603'456'000);
    CHECK(NtscTime(2'460'058, 30'000).field() == 60'001);
    CHECK(NtscTime(0, 30'000).next_vblank_end() == 147'606'126'920);

    SyncEvents sync;
    Pad pad;
    CHECK(!pad.sample().connected);
    CHECK(!sync.vblank_start.wait_after(0, 0ms));
    const auto last = sync.vblank_start.count();
    auto consumer = std::async(std::launch::async, [&] {
        CHECK(sync.vblank_start.wait_after(last, 2s));
        return pad.sample();
    });
    PadState input;
    input.connected = true;
    input.held = 0x4000;
    input.left_x = 17;
    pad.publish(input);
    input.held = 0;
    sync.vblank_start.signal();
    auto observed = consumer.get();
    CHECK(observed.connected && observed.held == 0x4000 && observed.left_x == 17);
    CHECK(pad.sample().held == observed.held);
    CHECK(sync.vblank_end.count() == 0);
    sync.vblank_end.signal();
    CHECK(sync.vblank_end.wait_after(0, 0ms));
    CHECK(!sync.vblank_end.wait_after(1, 0ms));
    CHECK(sync.draw_complete.count() == 0);
    sync.draw_complete.signal();
    sync.draw_complete.signal();
    CHECK(sync.draw_complete.count() == 2);
    input.connected = false;
    input.held = 1;
    pad.publish(input);
    CHECK(!pad.sample().connected && pad.sample().held == 0 && pad.sample().left_x == 128);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
