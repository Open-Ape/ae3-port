#pragma once
// The world outside of the console, as the services see it: disc, pads, date, memory cards. Everything that can differ from one run
// to the next comes through here, so a run with the same answers is the same run.
#include "chase.h"
#include "regional_disc.h"
#include "second_processor.h"
#include "steering.h"
#include "waiting.h"

#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace platform {
class Pads;
}

namespace ae3 {

class World final : public Outside {
public:
    // The date is that of the start; from there on it follows the console's time.
    World(RegionalDisc &disc, DateTime start, std::filesystem::path cards) : disc_(disc), start_(start), cards_(std::move(cards)) {}
    ~World();

    std::uint32_t disc_sectors() override { return disc_.sectors(); }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t *to) override { return disc_.read(sector, count, to); }
    void disc_read_begins(std::uint32_t sector, std::uint32_t count) override { disc_.expect(sector, count); }
    std::optional<AddedFile> added_file(std::string_view path) override { return disc_.added_file(path); }
    std::optional<AddedFile> added_file(std::int32_t handle) override { return disc_.added_file(handle); }
    std::string_view added_name(std::int32_t handle) override { return disc_.added_name(handle); }
    std::span<const std::int32_t> added_in(std::string_view directory) override { return disc_.added_in(directory); }
    Pad pad(unsigned port) override;

    // What a player has done, from a file: lines with the number of a field, and from this field on the pad's bytes: two for the buttons, where
    // a pressed one is a cleared bit, then right x and y, left x and y. The first line names the format. For tests, a line can also steer by
    // itself (chase.h), or write into the game's memory: "<field> text <address> <text>" or "<field> bytes <address> <bytes in hexadecimal>". So the name of
    // a stage that the player may choose already can become that of a later one, to see whether it runs. A pad that is not connected is "-".
    // `going_on`: only the lines that are whole. When the PC dies, the last one can be cut off or full of zeros, and again.h does not count that one either.
    // Extra draws can change when a sound or a random choice happens.
    // Follow the setting of the recording until the player takes over.
    bool farther(std::uint64_t field, bool chosen);
    void drew_farther(std::uint64_t field, bool active);
    void play(const std::filesystem::path &recorded, bool going_on = false);
    // What that file says about the mods of its run, as for_the_recording() in mods/list.h has given it then. Empty: it says nothing.
    const std::string &recorded_mods() const { return recorded_mods_; }
    const std::string &recorded_fps() const { return recorded_fps_; }
    // Another program does all that, field by field (steering.h). end() is called when it wants the game to end.
    void steered(std::function<void()> end);
    // From this field on the player has the pads, whatever the file still says (again.h)
    void hand_over_at(std::uint64_t field) { hands_over_ = field; }
    // Until then the memory cards are a copy, and from then on these; std::runtime_error with a sentence if they do not hold the same then
    void then_use_cards(std::filesystem::path real) { real_cards_ = std::move(real); }
    void note_saves_in(std::filesystem::path file) { saves_ = std::move(file); } // what the cards hold after each save (again.h)
    double way_to_player() const; // from 0 to 1, which is reached when the player has them
    const std::filesystem::path &cards() const { return cards_; } // the folder with the memory cards of this moment. Empty: there is none
    // The player's controllers and keyboard, and a file that gets what they send, in the form that play() reads: with the same date and memory
    // cards, it repeats the run. While a second pad is connected, its bytes stand behind those of the first. `mods`: for recorded_mods(); empty: no line.
    void use(platform::Pads &pads) { pads_ = &pads; }
    void record(const std::filesystem::path &file, const std::string &mods, const std::string &fps);
    void rumble(unsigned port, bool small, std::uint8_t large) override;
    bool read_main(std::uint32_t address, std::span<std::uint8_t> to) override;
    DateTime now() override;
    std::string card_folder(unsigned slot) override;
    bool is_same_card(const std::string &before, const std::string &now) override;
    void card_written(unsigned slot) override;
    void waits_for_files(bool begins) override;
    void note(const std::string &line) override;

private:
    void change_cards();

    std::optional<Waiting> waiting_;
    RegionalDisc &disc_;
    DateTime start_;
    std::filesystem::path cards_, real_cards_, copied_cards_, saves_;
    struct Both {
        Pad pads[2];
        std::optional<Chase> chase; // instead of the first one
    };
    std::map<std::uint64_t, Both> recorded_; // by field
    std::multimap<std::uint64_t, std::pair<Address, std::string>> texts_; // what is written into the memory, by field
    std::optional<Steering> steering_;
    std::function<void()> end_;
    std::uint64_t hands_over_ = 0;
    platform::Pads *pads_ = nullptr;
    std::FILE *record_ = nullptr;
    std::map<std::uint64_t, bool> farther_;
    bool written_farther_ = false;
    Both now_;                     // what the pads send in this field: asked once, so that a repeated run gets the same
    std::uint64_t now_field_ = ~0ull;
    std::string written_, recorded_mods_, recorded_fps_ = "original";
};

DateTime date_of_windows();                      // now, as the PS2's clock has it
DateTime date_from_text(const std::string &text); // 2026-12-22 19:30:00

} // namespace ae3
