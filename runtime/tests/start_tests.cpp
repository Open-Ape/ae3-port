// A player's start all the way to the console, without a window, a controller or any part of the game.
#include "made_up_disc.h"
#include "memory.h"
#include "mods/cards.h"
#include "program/before_the_game.h"
#include "program/ending.h"
#include "program/options.h"
#include "program/question.h"

namespace {

std::string with_program()
{
    auto disc = disc_with({});
    const std::string name = "SCUS_975.01;1";
    const auto next = 20 * sector_size + static_cast<unsigned char>(disc[20 * sector_size]);
    put(disc, next, 33 + name.size(), 1);
    put(disc, next + 2, 21);
    put(disc, next + 10, 128);
    put(disc, next + 32, name.size(), 1);
    std::memcpy(&disc[next + 33], name.data(), name.size());

    const auto elf = 21 * sector_size; // one segment, just the header itself
    std::memcpy(&disc[elf], "\x7f" "ELF\x01\x01", 6);
    put(disc, elf + 16, 2, 2), put(disc, elf + 18, 8, 2);
    put(disc, elf + 28, 52);
    put(disc, elf + 40, 52, 2), put(disc, elf + 42, 32, 2), put(disc, elf + 44, 1, 2);
    put(disc, elf + 52, 1), put(disc, elf + 60, ram.start);
    put(disc, elf + 68, 128), put(disc, elf + 72, 128);
    return disc;
}

Options with_a_mod_in(const Folder &folder, const std::string &more) // everything that a start needs, one mod that is on, and a normal save
{
    claim_address_space();
    Options options;
    options.image = folder.path;
    options.disc = folder.path / "disc.iso";
    options.settings_file = folder.path / "ae3-port.ini";
    options.session = folder.path / "logs";
    options.cards = folder.path / "cards";
    options.mods.players = folder.path / "mods";
    options.mods.port_version = "0.1.4";
    folder.write("disc.iso", with_program());
    std::filesystem::copy_file(argument("game"), folder.path / "game.elf");
    folder.write("game.json", R"({"image_base":"03000000","runtime_missing":"06000000","arithmetic":"exact","link":"game","functions":{}})");
    folder.write("mods/test/mod.json", R"({"format":1,"id":"test","name":"Test","version":"1.0.0","game":"ape-escape-3")" + more + "}");
    folder.write("mods/list.json", R"({"format":1,"mods":[{"id":"test","on":true}]})");
    folder.write("cards/card1/marker", "save");
    return options;
}

void junction(std::filesystem::path link, std::filesystem::path target)
{
    std::filesystem::create_directories(link.parent_path());
    const auto command = "mklink /J \"" + link.make_preferred().string() + "\" \"" + target.make_preferred().string() + "\" > nul";
    CHECK(std::system(command.c_str()) == 0);
}

void keep_live_cards()
{
    const Folder folder;
    Options options;
    options.settings.keep = 1;
    options.session = folder.path / "logs";
    const auto recovered = options.session / "2026-12-23 09-00-00";
    const auto old = options.session / "2026-12-23 09-10-00";
    options.cards = recovered / "cards";
    folder.write(recovered / "ae3-port.log", "old session");
    folder.write(options.cards / "card1/marker", "live");
    folder.write(old / "ae3-port.log", "unused");
    make_session(options, {});
    CHECK(std::filesystem::exists(options.cards / "card1/marker"));
    CHECK(!std::filesystem::exists(old));

    // A temporary --cards overrides the configured save folder for one run.
    const auto all = recovered.parent_path();
    const auto backup = all / "recovered";
    const auto inputs = all / "old root";
    folder.write(backup / "ae3-port.log", "old session");
    folder.write(backup / "cards/card2/marker", "second save");
    folder.write(inputs / "ae3-port.log", "old session");
    folder.write(inputs / "again/buttons.txt", "replay");
    options.settings_file = folder.path / "ae3-port.ini";
    options.settings.cards = "logs/recovered/cards";
    options.cards = folder.path / "temporary";
    options.session = all;
    make_session(options, inputs / "again");
    CHECK(content(recovered / "cards/card1/marker") == "live");
    CHECK(content(backup / "cards/card2/marker") == "second save");
    CHECK(content(inputs / "again/buttons.txt") == "replay");

    // Another selection must not make a former live save disposable.
    options.session = all;
    options.settings.cards = "cards";
    make_session(options, {});
    CHECK(content(backup / "cards/card2/marker") == "second save");
    CHECK(!std::filesystem::exists(inputs));

    // A save itself can be a junction under an otherwise ordinary slot.
    const auto nested = all / "older";
    const auto save = nested / "cards/card2/SAVE";
    const auto link = options.cards / "card2/SAVE";
    const auto broken = options.cards / "card1/old";
    folder.write(nested / "ae3-port.log", "old session");
    std::filesystem::create_directories(save);
    junction(link, save);
    junction(broken, folder.path / "gone");
    options.session = all;
    make_session(options, {});
    folder.write(save / "new progress", "newer");
    std::filesystem::remove(link);
    std::filesystem::remove(broken);
    CHECK(std::filesystem::is_directory(nested / "keep saves"));
    options.cards = folder.path / "other cards";
    options.session = all;
    make_session(options, {});
    CHECK(content(save / "new progress") == "newer");

    // A mod can keep progress on either set of cards. Keep the target even after the junction goes.
    for (const auto &cards : {options.cards, mods::cards_with_mods(options.cards)}) {
        const auto recording = all / cards.filename();
        const auto slot = cards == options.cards ? "mods" : "mods/test";
        const auto kept = recording / "cards/mods/test/always.bin";
        const auto linked = cards / slot;
        folder.write(recording / "ae3-port.log", "old session");
        folder.write(kept, "progress");
        junction(linked, recording / "cards" / slot);
        options.session = all;
        make_session(options, {});
        CHECK(std::filesystem::is_directory(recording / "keep saves"));
        std::filesystem::remove(linked);
        options.session = all;
        make_session(options, {});
        CHECK(content(kept) == "progress");
    }

    options.session = all;
    options.input = inputs / "buttons.txt";
    folder.write(inputs / "ae3-port.log", "old session");
    folder.write(options.input, "recording");
    folder.write(old / "ae3-port.log", "unused");
    make_session(options, {});
    CHECK(content(options.input) == "recording");
    CHECK(!std::filesystem::exists(old));
}

enum class Folders { together, linked, recovered };

void recording_folder(Folders layout)
{
    const Folder folder;
    Options options = with_a_mod_in(folder, "");
    options.mods.on = false;
    if (layout == Folders::together)
        options.session = options.cards;
    else if (layout == Folders::linked) {
        std::filesystem::create_directories(options.cards / "recordings");
        junction(options.session, options.cards / "recordings");
    } else {
        const auto old = options.session / "old";
        folder.write(old / "ae3-port.log", "old session");
        options.cards = old / "custom cards";
        folder.write(options.cards / "card1/marker", "save");
    }
    folder.write(options.cards / "other/file", "private");
    const Questions script{};
    Ending ending;
    Start game(options, script, ending);
    CHECK(game.prepare() && game.outside && game.outside->cards() == options.cards);
    CHECK(content(options.cards / "card1/marker") == "save");
    CHECK(content(options.cards / "other/file") == "private");
    if (layout == Folders::recovered)
        CHECK(same_files(options.session / "cards", options.cards));
    else {
        CHECK(!std::filesystem::exists(options.session / "cards"));
        CHECK(content(options.log).find("recording would include itself") != std::string::npos);
    }
}

void player(bool go_on, bool apart = false, bool identical = false)
{
    const Folder folder;
    Options options = with_a_mod_in(folder, "");
    options.regional_off = true;
    options.settings.jp_costumes = true;
    options.settings.quick_station = false;
    folder.write("mods/start.txt", "bad starts 0\nport 0.1.4\nmods test\nbegins\n");
    const auto earlier = options.session / "2026-12-23 09-00-00";
    std::string log = "The console's clock starts at 2026-12-23 09:00:00\nSpace station room sounds load without the DVD wait\n";
    if (apart) {
        // A visual mod with separate saves can be off today and absent from the recording.
        log += std::string(apart_notice) + "\n";
        folder.write("cards with mods/card1/marker", "save");
        if (!identical) folder.write("cards/card1/marker", "normal");
    }
    folder.write(earlier / "ae3-port.log", log);
    folder.write(earlier / "buttons.txt", "# reape3 input 1\n0 fps 60\n5004 ffff80808080\n5100 ff"); // power cut
    folder.write(earlier / "cards/card1/marker", "save");

    const std::vector<std::pair<std::string, bool>> answers = {{"Start without mods", true}, {"go on from there", go_on}};
    std::size_t next = 0;
    Questions script{[&](const std::string &text, bool choice) {
        CHECK(choice && next < answers.size() && text.find(answers[next].first) != text.npos);
        if (next == 1) {
            CHECK(text.find("Yes") != text.npos && text.find("No") != text.npos);
            CHECK(text.find("unsaved progress") != text.npos);
        }
        return answers[next++].second;
    }};
    Ending ending;
    Start game(options, script, ending);
    CHECK(game.prepare());
    CHECK(next == answers.size() && !options.mods.on && game.list_of_mods.on.empty());
    CHECK(!options.settings.jp_costumes && options.settings.quick_station == go_on);
    CHECK(game.going_on == go_on && game.outside && options.session != earlier);
    CHECK(options.cards == folder.path / (apart && go_on ? "cards with mods" : "cards"));
    CHECK(mods::saves_apart(game.list_of_mods) == (apart && go_on));
    CHECK(same_files(options.session / "cards", options.cards));
    if (go_on || !apart) CHECK(same_files(earlier / "cards", options.cards));
    if (go_on) {
        CHECK(options.input == earlier / "buttons.txt" && options.date == "2026-12-23 09:00:00");
        CHECK(game.outside->cards() == options.session / "cards on the way");
        CHECK(same_files(game.outside->cards(), options.cards));
    } else {
        CHECK(options.input.empty() && game.outside->cards() == options.cards);
        CHECK(!std::filesystem::exists(options.session / "cards on the way"));
    }
}

void failed_scan()
{
    const Folder folder;
    Options options = with_a_mod_in(folder, R"(,"changes":"progress")");
    const auto normal = options.cards;
    auto nested = normal;
    for (int depth = 0; depth < 17; ++depth) nested /= "one";
    std::filesystem::create_directories(nested);
    int told = 0;
    Questions script{[&](const std::string &text, bool choice) {
        CHECK(!choice && text.ends_with("So this start goes without mods."));
        ++told;
        return false;
    }};
    Ending ending;
    Start game(options, script, ending);
    CHECK(game.prepare() && told == 1 && game.list_of_mods.on.empty());
    CHECK(options.cards == normal && !std::filesystem::exists(mods::cards_with_mods(normal)));
    CHECK(content(normal / "card1/marker") == "save");
}

void own_saves(bool copy) // the first start with them, without Open-Ape
{
    const Folder folder;
    Options options = with_a_mod_in(folder, R"(,"changes":"progress")");
    const auto normal = options.cards;
    int asked = 0;
    Questions script{[&](const std::string &text, bool choice) {
        CHECK(choice && !asked++ && text.find("Test keeps its saves apart from your normal ones. Begin with a copy") == 0);
        CHECK(content(folder.path / "mods/start.txt").ends_with("\nended\n")); // whoever ends the program here has had no bad start
        return copy;
    }};
    Ending ending;
    Start game(options, script, ending);
    CHECK(game.prepare() && asked == 1 && game.list_of_mods.on.size() == 1);
    CHECK(options.cards == folder.path / "cards with mods" && game.outside->cards() == options.cards);
    CHECK(std::filesystem::exists(options.cards / "card1/marker") == copy && content(normal / "card1/marker") == "save");
    CHECK(content(folder.path / "mods/start.txt").ends_with("\nbegins\nloaded\n"));
    std::string problem;
    CHECK(!mods::could_begin_with_a_copy(game.list_of_mods, normal, problem) && problem.empty()); // the next start does not ask again
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words, {{"keep_live_cards", keep_live_cards},
                                    {"log_in_cards", [] { recording_folder(Folders::together); }},
                                    {"linked_log", [] { recording_folder(Folders::linked); }},
                                    {"cards_in_log", [] { recording_folder(Folders::recovered); }},
                                    {"go_on", [] { player(true); }}, {"start_anew", [] { player(false); }},
                                    {"apart", [] { player(true, true); }}, {"same_cards", [] { player(true, true, true); }},
                                    {"decline_apart", [] { player(false, true); }}, {"failed_scan", failed_scan},
                                    {"own_saves", [] { own_saves(true); }}, {"own_saves_empty", [] { own_saves(false); }}});
}
