// Confirm the live boundary and the original six-byte recording format together. No game or controller needed.
#include "check.h"
#include "clock.h"
#include "program/world.h"
#include "platform/settings.h"
#include "platform/tests/fake_pad.h"

#include <windows.h>

#include <fstream>
#include <string>

using namespace ae3;

namespace {

void record_and_play(RegionalDisc &disc, const std::filesystem::path &file)
{
    auto settings = platform::Settings::read("[controllers]\nstick = direct\n[controller dualsense]\ncross = touchpad\n");
    platform::Pads pads(made_up(settings));
    auto one = std::make_shared<Fake>("DualSense", "dualsense", "usb", "1");
    auto two = std::make_shared<Fake>("Pro", "switch2", "usb", "2");
    pads.add(one);
    pads.add(two);
    one->send({platform::button::touchpad, {129, 128}, {}, 0, 0});
    two->send({platform::button::start, {}, {}, 0, 0});
    {
        World live(disc, {}, {});
        live.use(pads);
        live.record(file, "a mod", "144");
        live.drew_farther(0, false);
        CHECK(!live.farther(0, false));
        CHECK(bytes_of(live.pad(1)) == "f7ff80808080");
        one->send({});
        two->leave();
        CHECK(bytes_of(live.pad(0)) == "ffbfae808080"); // same field, even though both reports have changed
        console_time.go_to(PictureClock::field_start(1));
        CHECK(bytes_of(live.pad(0)) == "ffff80808080");
        CHECK(!live.pad(1).connected);
        live.drew_farther(5, true);
        CHECK(live.farther(5, true) && live.farther(6, true));
        live.drew_farther(9, false);
        CHECK(!live.farther(9, false));
    }
    settings = {};
    one->send({platform::button::square, {}, {}, 0, 0});
    console_time = {};
    World replay(disc, {}, {});
    replay.use(pads);
    replay.play(file);
    CHECK(!replay.farther(4, true) && replay.farther(5, false) && replay.farther(8, false));
    CHECK(!replay.farther(9, true));
    CHECK(replay.recorded_fps() == "144" && replay.recorded_mods() == "a mod");
    CHECK(bytes_of(replay.pad(0)) == "ffbfae808080");
    CHECK(bytes_of(replay.pad(1)) == "f7ff80808080");
    console_time.go_to(PictureClock::field_start(1));
    CHECK(bytes_of(replay.pad(0)) == "ffff80808080");
    CHECK(!replay.pad(1).connected);
}

} // namespace

int main()
{
    // An empty volume descriptor is enough to construct the world.
    const auto folder = std::filesystem::temp_directory_path() / ("comfort-input-" + std::to_string(GetCurrentProcessId()));
    CHECK(std::filesystem::create_directory(folder));
    const auto image = folder / "disc.bin", recording = folder / "buttons.txt";
    {
        std::string bytes(17 * DiscImage::sector_size, '\0');
        bytes.replace(16 * DiscImage::sector_size, 6, "\x01" "CD001");
        bytes[16 * DiscImage::sector_size + 80] = 17;
        CHECK(std::ofstream(image, std::ios::binary).write(bytes.data(), bytes.size()));
        DiscImage base(image);
        RegionalDisc disc(base);
        record_and_play(disc, recording);
        for (const bool on : {false, true}) {
            {
                World live(disc, {}, {});
                live.record(recording, "", "60");
                live.drew_farther(0, on);
                live.drew_farther(1, on);
            }
            World replay(disc, {}, {});
            replay.play(recording);
            CHECK(replay.farther(0, !on) == on && replay.farther(10, !on) == on);
            replay.hand_over_at(11);
            CHECK(replay.farther(11, !on) == !on); // even if no button is read this field
        }
        std::ofstream(recording) << "# reape3 input 1\n1 ffff80808080\n";
        World old(disc, {}, {});
        old.play(recording);
        CHECK(old.recorded_fps() == "original" && old.farther(0, true));
        World resumed(disc, {}, {});
        resumed.play(recording, true);
        CHECK(!resumed.farther(0, true));
        resumed.hand_over_at(1);
        console_time.go_to(PictureClock::field_start(2));
        resumed.pad(0);
        CHECK(resumed.farther(2, true));
        // The PC has died while the last line was written. On going on after a stop only the whole lines count, and a recording that somebody names has to be whole.
        const std::string whole = "# reape3 input 1\n0 fps 60\n0 ffff80808080\n", last_line = "0 f7ff80808080\n";
        for (std::size_t size = 1; size < last_line.size(); size++)
            for (const std::string &rest : {std::string(), std::string(300, '\0')}) {
                std::ofstream(recording, std::ios::binary) << whole + last_line.substr(0, size) + rest;
                World again(disc, {}, {}), strict(disc, {}, {});
                again.play(recording, true);
                console_time = {};
                CHECK(again.recorded_fps() == "60" && bytes_of(again.pad(0)) == "ffff80808080");
                bool taken = true;
                try {
                    strict.play(recording);
                } catch (const std::runtime_error &) {
                    taken = false;
                }
                CHECK(taken == (size + 1 == last_line.size() && rest.empty())); // all of it but the end of the line
            }
        for (const auto bad : {"0 fps 61", "0 fps 60\n0 fps original", "1 ffff80808080\n0 fps 60"}) {
            std::ofstream(recording) << "# reape3 input 1\n" << bad << '\n';
            try {
                World invalid(disc, {}, {});
                invalid.play(recording);
                CHECK(false);
            } catch (const std::runtime_error &e) {
                CHECK(std::string_view(e.what()).find("frame rate") != std::string_view::npos);
            }
        }
    }
    std::filesystem::remove(recording);
    std::filesystem::remove(image);
    std::filesystem::remove(folder);
}
