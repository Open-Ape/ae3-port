#pragma once
// Everything that has to be there before the console can run. The files of mods and the disc service refer to one another and stay in place.
#include "again.h"
#include "mods/code.h"
#include "mods/start.h"
#include "world.h"

#include <map>
#include <memory>
#include <optional>

namespace ae3 {

struct Ending;
struct Options;
struct Questions;

class Start {
    struct Close {
        void operator()(void *handle) const;
    };
    std::map<std::wstring, std::unique_ptr<void, Close>> playing; // until the cards are no longer in use
    std::optional<DiscImage> image_of_disc;
    std::optional<JapaneseDisc> second_disc;
    mods::Keep keep;

public:
    Start(Options &o, const Questions &q, Ending &e) : options(o), questions(q), ending(e) {}
    Start(const Start &) = delete;
    bool prepare(); // once, after have_disc(). False if the player wants to stop

    void give_back_cards() { playing.clear(); } // after a failed start, before the player reads why

    GameMap map;
    mods::List list_of_mods;
    std::optional<mods::Code> code_of_mods;
    std::optional<RegionalDisc> regional_disc;
    std::optional<World> outside;
    bool going_on = false;

private:
    Options &options;
    const Questions &questions;
    Ending &ending;
    std::string not_offered, answer_about_mods; // for the log, which is not open yet
    struct Choices;
    Choices choices_now(const mods::List &list) const;
    static Choices choices_of(const EarlierStart &start);
    void protect_cards(const std::filesystem::path &normal);
    bool have_place_for_cards();
    void keep_cards(const std::filesystem::path &cards, const std::filesystem::path &copy);
    void begin_with(const mods::List &list, const mods::LastStart &last_time);
    void check_mods_of(mods::List &list, const mods::LastStart &last_time);
    mods::List mods_of(const EarlierStart &start, const mods::LastStart &last_time, std::string &why_not, std::string &lost_disc);
    std::optional<EarlierStart> start_to_go_on_from(const mods::LastStart &last_time, Choices &wanted, DiscImage &disc, JapaneseDisc &japanese_disc);
    void ask_about_mods(const mods::LastStart &last);
    void copy_saves(const mods::LastStart &last_time);
};

} // namespace ae3
