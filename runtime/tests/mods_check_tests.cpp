// Whether mods fit the game, and what --check-mods prints about them (mods/check.h). docs/mods/examples/mods has the mods, and its page the sentences.
#include "mods/check.h"
#include "mods/files.h"
#include "mods/json_text.h"
#include "mods/sums.h"
#include "mods_tests.h"
#include "picture_file.h" // renderer/

#include <map>
#include <set>
#include <sstream>

using namespace ae3;
using namespace ae3::mods;
namespace fs = std::filesystem;

namespace {

void same(const std::string &where, const std::string &got, const std::string &wanted)
{
    if (got != wanted)
        std::fprintf(stderr, "%s: \"%s\" and not \"%s\"\n", where.c_str(), got.c_str(), wanted.c_str());
    CHECK(got == wanted);
}

std::string picture(std::uint32_t side) // a PNG file
{
    const std::vector<std::uint8_t> file = renderer::packed_png(side, side, std::vector<std::uint8_t>(std::size_t{side} * side * 4, 100));
    return std::string(file.begin(), file.end());
}

std::vector<JsonText> lines_of(const std::string &answer) // each one is an object
{
    std::vector<JsonText> lines;
    std::istringstream in(answer);
    for (std::string line; std::getline(in, line);)
        lines.push_back(JsonText::read(line));
    return lines;
}
std::string text_in(const JsonText &line, const char *name) { return line.find(name) ? line.find(name)->text() : ""; }
std::string first_in(const JsonText &line, const char *name) { return line.find(name)->items().empty() ? "" : line.find(name)->items()[0].text(); }

// The tiny game as a finished image has it: that one says for each function how it takes its arguments
GameMap game_for_code()
{
    GameMap map = load_tiny_game();
    for (Function &f : map.functions)
        f.in = {"a0"}, f.out = "v0", f.has_places = true;
    return map;
}
// One of those from tests/mods, and needs.json for all functions
void write_code(const Folder &folder, const std::string &where, const char *object, const GameMap &map)
{
    std::string forms;
    for (const Function &f : map.functions)
        forms += (forms.empty() ? "\"" : ", \"") + f.name.substr(5) + "\": { \"in\": [\"a0\"], \"out\": \"v0\" }";
    folder.write(where + "/" + object, content(argument("objects") / object));
    folder.write(where + "/needs.json", "{ \"format\": 1, \"interface\": 0, \"discs\": [\"us\", \"eu\", \"jp\"], \"forms\": { " + forms + " } }");
}

// What the page of the launcher says about a mod that is on has to be what the next start does with it
void agrees_with_a_start(const Wish &wish, const GameMap &map)
{
    List list = read_list(wish);
    std::string begun;
    check_against_game(list, map, [&](std::string_view mod) { begun += std::string(mod) + " "; });
    std::map<std::string, std::string> starts; // id -> the sentence. Empty: it runs
    for (const Mod &mod : list.on)
        starts[mod.id] = "";
    for (const LeftOut &out : list.left_out)
        starts[out.id] = out.because.sentence;
    std::size_t seen = 0;
    for (const JsonText &line : lines_of(check_mods(wish, "json", "cards", &map)))
        if (line.find("id") && starts.contains(text_in(line, "id"))) {
            seen++;
            same(text_in(line, "id"), text_in(line, "state") == "fits" ? "" : first_in(line, "says"), starts[text_in(line, "id")]);
        }
    CHECK(seen == starts.size() && seen > 0);
    for (const Mod &mod : list.on)
        CHECK(begun.find(mod.id + " ") != begun.npos);
}

void nothing_there()
{
    const GameMap map = load_tiny_game();
    const Folder folder;
    Wish wish{.on = true, .players = folder.path / "mods", .ours = folder.path / "ours", .single = {}, .without = {}, .release = "SCUS_975.01",
              .port_version = "0.1.4"};
    CHECK(check_mods(wish, "json", folder.path / "cards", &map) == R"({"format":1,"port":"0.1.4","interface":0,"disc":"us","compared":true,"cards":"cards","says":[]})");
    CHECK(!check_mods(wish, "text", folder.path / "cards", nullptr).empty() && !std::filesystem::exists(wish.players)); // nobody makes it
    wish.release = "SCES_536.42"; // the disc is known, and there is no game for it
    CHECK(check_mods(wish, "json", folder.path / "cards", nullptr) == R"({"format":1,"port":"0.1.4","interface":0,"disc":"eu","compared":false,"cards":"cards","says":[]})");
    wish.release.clear(); // nor a disc. The slash at the end of the folder does not matter
    CHECK(check_mods(wish, "json", folder.path / "cards/", nullptr) == R"({"format":1,"port":"0.1.4","interface":0,"disc":"","compared":false,"cards":"cards","says":[]})");
}

void looks_at_each() // from the highest on, and says so before
{
    const GameMap map = load_tiny_game();
    const Folder folder;
    List list;
    list.disc = Disc::us;
    for (const char *id : {"a", "b"}) {
        Mod &mod = list.on.emplace_back();
        mod.id = mod.name = id, mod.folder = folder.path / id;
    }
    std::string begun;
    check_against_game(list, map, [&](std::string_view mod) { begun += mod; });
    CHECK(begun == "ab" && list.on.size() == 2 && list.left_out.empty());
}

void all_examples() // docs/mods/examples/mods
{
    const GameMap map = load_tiny_game();
    const Folder folder;
    const fs::path mods = folder.path / "mods";
    fs::copy(argument("examples") / "mods", mods, fs::copy_options::recursive);
    const Wish wish{
        .on = true, .players = mods, .ours = folder.path / "ours", .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
    const auto lines = lines_of(check_mods(wish, "json", folder.path / "cards", &map));
    same("the first line", text_in(lines.at(0), "disc") + ", " + text_in(lines[0], "cards"), "us, cards");
    std::map<std::string, const JsonText *> by_folder;
    for (std::size_t i = 1; i < lines.size(); i++) {
        const fs::path its = fs::path(std::u8string(reinterpret_cast<const char8_t *>(text_in(lines[i], "folder").c_str())));
        CHECK(its.is_absolute() && fs::equivalent(its.parent_path(), mods) && by_folder.emplace("mods/" + its.filename().string(), &lines[i]).second);
        CHECK(text_in(lines[i], "from") == "player" && lines[i].find("wins")->items().empty());
    }
    const auto rows = examples("mods");
    CHECK(rows.size() == by_folder.size());
    for (const auto &row : rows) {
        CHECK(row.size() == 4 && by_folder.contains(row[0]));
        const JsonText &line = *by_folder[row[0]];
        same(row[0], text_in(line, "state"), row[1]);
        same(row[0], text_in(line, "why"), row[2]);
        same(row[0], first_in(line, "says"), row[3]);
        CHECK(row[2] == "" ? !line.find("why") : text_in(line, "sum").size() == 64 || row[0] == "mods/broken-no-mod-json");
    }
    std::ifstream page(argument("examples") / "README.md"); // the second table: what they have, and their sums
    int seen = 0;
    for (std::string text; std::getline(page, text);)
        for (const char *name : {"moon-jump", "look-with-files", "one-picture", "what-the-sum-leaves-out"})
            if (text.starts_with("| `" + std::string(name) + "` | ")) {
                const JsonText &line = *by_folder[std::string("mods/") + name];
                same(name,
                     "| `" + std::string(name) + "` | " + first_in(line, "kinds") + " | " + text_in(line, "changes") + " | " +
                         (line.find("source")->yes_or_no() ? "true" : "false") + " | " + text_in(line, "sum") + " |",
                     text);
                CHECK(line.find("kinds")->items().size() == 1 && text_in(line, "code_sum").empty());
                seen++;
            }
    CHECK(seen == 4);
    // First those of the list in their order, then the others by their ids
    const JsonText list = JsonText::read_file(mods / "list.json");
    std::size_t next = 1;
    for (const JsonText &one : list.find("mods")->items())
        same("the order", text_in(lines[next++], "id"), one.find("id")->text());
    for (; next + 1 < lines.size(); next++)
        CHECK(next == list.find("mods")->items().size() || text_in(lines[next], "id") <= text_in(lines[next + 1], "id"));
    agrees_with_a_start(wish, map);
}

std::string json_for(const std::string &id, const std::string &more = "") // mod.json
{
    return "{ \"format\": 1, \"id\": \"" + id + "\", \"name\": \"The " + id + "\", \"version\": \"1.0.0\", \"game\": \"ape-escape-3\"" + more + " }";
}
std::vector<std::string> names_in(const JsonText &object)
{
    std::vector<std::string> result;
    for (const auto &[name, value] : object.members())
        result.push_back(name);
    return result;
}

void every_state() // of a mod, and of the player's list
{
    const GameMap map = game_for_code();
    const Folder folder;
    Wish wish{.on = true, .players = folder.path / "mods", .ours = folder.path / "port/mods", .single = {}, .without = {"fits", "ours"},
              .release = "SCES_536.42", .port_version = "0.1.4"};
    folder.write("mods/fits/mod.json", json_for("fits", ", \"changes\": \"progress\", \"discs\": [\"eu\"], \"needs\": [{ \"id\": \"ours\" }]"));
    folder.write("mods/fits/textures/" + std::string(32, 'a') + "-1x1-c32.png", picture(1));
    folder.write("mods/fits/source/a.c", "a");
    folder.write("mods/new-code/mod.json", json_for("new-code", R"(, "changes": "mode")"));
    write_code(folder, "mods/new-code/code", "around.o", map);
    folder.write("mods/other-code/mod.json", json_for("other-code"));
    write_code(folder, "mods/other-code/code", "around.o", map);
    folder.write("mods/needs-code/mod.json", json_for("needs-code", ", \"needs\": [{ \"id\": \"new-code\" }]"));
    folder.write("mods/code-and-more/mod.json",
                 json_for("code-and-more", ", \"needs\": [{ \"id\": \"golden-net\" }]")); // not allowed either, but that is not all
    write_code(folder, "mods/code-and-more/code", "around.o", map);
    folder.write("mods/not-with-fits/mod.json", json_for("not-with-fits", ", \"not_with\": [\"fits\"]"));
    folder.write("port/mods/ours/mod.json", json_for("ours"));
    folder.write("port/manifest.json", R"({"files":[{"path":"mods/ours/mod.json"}]})");
    folder.write("port/mods/ours/files/a", "a");
    folder.write(
        "mods/list.json",
        R"({ "format": 1, "mods": [{ "id": "golden-net", "on": true }, { "id": "removed" }, { "id": "fits", "on": true }, { "id": "new-code", "on": true },
        { "id": "other-code", "on": true }, { "id": "needs-code", "on": true }, { "id": "ours", "on": true }] })");
    wish.allowed_code["other-code"] = std::string(64, '5');
    // --without is for one start: nobody asks about that here, and it only counts for the name of the folder with the saves
    const std::string text = check_mods(wish, "json", folder.path / "cards", &map);
    std::vector<std::string> answers;
    for (const JsonText &line : lines_of(text))
        if (line.find("id"))
            answers.push_back(text_in(line, "id") + ", " + text_in(line, "from") + ", " + text_in(line, "state") + ", " + text_in(line, "why") +
                              ": " + first_in(line, "says"));
    const std::vector<std::string> wanted{
        "fits, player, fits, : ",
        "new-code, player, asks, : It has program code that you have not allowed yet.",
        "other-code, player, asks, : Its program code has changed since you allowed it.",
        "needs-code, player, left out, needs: It needs The new-code, whose program code you have not allowed yet.",
        "ours, port, fits, : ",
        "code-and-more, player, left out, needs: It needs golden-net, which is not here.",
        "not-with-fits, player, left out, not_with: It does not work together with The fits, which is higher in the list."};
    CHECK(answers.size() == wanted.size());
    for (std::size_t i = 0; i < wanted.size(); i++)
        same("a line", answers[i], wanted[i]);
    const auto lines = lines_of(text);
    CHECK(text_in(lines[0], "disc") == "eu" && lines[0].find("says")->items().empty());
    same("without the one that keeps its saves apart", text_in(lines[0], "cards"), "cards");
    CHECK(text_in(lines[1], "changes") == "progress" && text_in(lines[2], "changes") == "mode");
    CHECK(lines[1].find("source")->yes_or_no() && text_in(lines[1], "code_sum").empty() && text_in(lines[2], "code_sum").size() == 64 &&
          first_in(lines[2], "kinds") == "code");
    CHECK(text.find('\n') != text.npos && text.back() == '}');

    // The entries are those of the examples for launchers, in the same order, and `why` only where a mod is left out.
    std::ifstream in(argument("examples") / "check/good-every-state.txt");
    std::string example;
    std::getline(in, example);
    CHECK(names_in(JsonText::read(example)) == names_in(lines[0]));
    CHECK(lines[0].find("compared")->yes_or_no() && JsonText::read(example).find("compared")->yes_or_no());
    std::map<std::string, std::vector<std::string>> names;
    while (std::getline(in, example))
        names[text_in(JsonText::read(example), "state")] = names_in(JsonText::read(example));
    CHECK(names.size() == 3);
    for (std::size_t i = 1; i < lines.size(); i++)
        CHECK(names_in(lines[i]) == names.at(text_in(lines[i], "state")));

    Wish start = wish;
    for (const std::vector<std::string> &without : {std::vector<std::string>{}, {"-"}, {"new-code"}}) {
        start.without = without;
        const std::string all = check_mods(start, "json", folder.path / "cards", &map);
        CHECK(text_in(lines_of(all)[0], "cards") == "cards with mods" && all.substr(all.find('\n')) == text.substr(text.find('\n')));
    }
    start.without = {"ours"}; // which that one needs
    CHECK(text_in(lines_of(check_mods(start, "json", folder.path / "cards", &map))[0], "cards") == "cards");
    start.without.clear();
    agrees_with_a_start(start, map);

    // With mods switched off as a whole the page still says all that. A start would use the normal saves then.
    wish.on = false;
    const std::string off = check_mods(wish, "json", folder.path / "cards", &map);
    CHECK(text_in(lines_of(off)[0], "cards") == "cards" && off.substr(off.find('\n')) == text.substr(text.find('\n')));
    // --mod comes first, and nobody has to allow its code. The one with the same id has no line. It keeps its saves apart as well.
    wish.single = folder.path / "work";
    folder.write("work/mod.json", json_for("new-code", ", \"changes\": \"progress\""));
    write_code(folder, "work/code", "around.o", map);
    const auto with_single = lines_of(check_mods(wish, "json", folder.path / "cards", &map));
    CHECK(with_single.size() == lines.size() && text_in(with_single[1], "id") == "new-code" && text_in(with_single[1], "state") == "fits" &&
          text_in(with_single[1], "folder").ends_with("\\work"));
    CHECK(text_in(with_single[0], "cards") == "cards with mods");
    int same_id = 0;
    for (const JsonText &line : with_single)
        same_id += text_in(line, "id") == "new-code";
    CHECK(same_id == 1);

    // The list cannot be read: the sentence stands in the first line, and no mod is on. Marks in a sentence and in a name do not break the line.
    wish.on = true, wish.single.clear();
    folder.write("mods/list.json", "{ \"format\": 1, \"mods\": [ tr");
    folder.write(
        "mods/quotes/mod.json",
        R"({ "format": 1, "id": "quotes", "name": "<b>\"Back\\slash\"</b> \u00e4 \uD83D\uDC12", "version": "1.0.0", "game": "ape-escape-3" })");
    const auto broken = lines_of(check_mods(wish, "json", folder.path / "cards", &map));
    same("a broken list", first_in(broken[0], "says"),
         "The list of mods cannot be read, so no mod runs. list.json, line 1, column 26: a value has to stand here.");
    CHECK(broken.size() == 9 && text_in(broken.back(), "name") == "<b>\"Back\\slash\"</b> \xC3\xA4 \xF0\x9F\x90\x92");
    const std::string for_people = check_mods(wish, "text", folder.path / "cards", nullptr);
    CHECK(for_people.starts_with("ae3-port 0.1.4, your disc is European, saves in \"cards\"\nThe list of mods cannot be read") &&
          for_people.find("\n\nThe fits 1.0.0, off: left out\n  It needs The ours, which is switched off.\n") != for_people.npos);
}

void without_a_game() // no disc: a mistake in values.json shows all the same, and nobody says what the game would have there
{
    const Folder folder;
    const Wish wish{.on = true, .players = folder.path / "mods", .ours = {}, .single = {}, .without = {}, .release = {}, .port_version = "0.1.4"};
    folder.write("mods/right/mod.json", json_for("right"));
    folder.write("mods/right/values.json", R"([{ "at": "0062A0F0", "kind": "u8", "was": 1, "is": 2, "abuot": "" }])");
    folder.write("mods/wrong/mod.json", json_for("wrong"));
    folder.write("mods/wrong/values.json", R"([{ "at": "0062A0F", "kind": "u8", "was": 1, "is": 2 }])");
    const auto lines = lines_of(check_mods(wish, "json", folder.path / "cards", nullptr));
    CHECK(lines.size() == 3 && text_in(lines[1], "state") == "fits" && text_in(lines[2], "state") == "left out" && text_in(lines[2], "why") == "broken");
    same("wrong", first_in(lines[2], "says"), "values.json, line 1, column 10: an address has eight hexadecimal digits.");
    CHECK(check_mods(wish, "text", folder.path / "cards", nullptr)
              .find("The right 1.0.0, off: fits\n  For its maker: values.json, line 1, column 64: nobody knows the entry \"abuot\"\n") != std::string::npos);

    // What is worth knowing about its files is about the disc that is known. Without one the sentence names those on which it is true.
    folder.write("mods/right/files.jp/sound/se/a.hd", "a");
    for (const auto &[release, sentence] : {std::pair("", "On the Japanese disc it has only one half of a sound bank"),
                                            {"SCPS_150.96", "It has only one half of a sound bank"}, {"SCUS_975.01", ""}}) {
        Wish one = wish;
        one.release = release;
        const std::string said = first_in(lines_of(check_mods(one, "json", folder.path / "cards", nullptr))[1], "says");
        CHECK(said.starts_with(sentence) && said.empty() == !*sentence);
    }
}

// What a mod takes from the Japanese disc. The entries, the words and the sentences are those of the examples for launchers
void japanese_disc()
{
    const GameMap map = load_tiny_game();
    const Folder folder;
    const std::string more = ", \"from_disc\": { \"disc\": \"jp\", \"files\": [\"stage/asia_c\"], \"what\": \"Two more places\"";
    folder.write("mods/more-places/mod.json", json_for("more-places", more + " }"));
    folder.write("mods/must-have-places/mod.json", json_for("must-have-places", more + ", \"needed\": true }"));
    folder.write("mods/list.json", R"({ "format": 1, "mods": [{ "id": "more-places", "on": true }, { "id": "must-have-places", "on": true }] })");
    Wish wish{.on = true, .players = folder.path / "mods", .ours = {}, .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
    int asked = 0;
    const auto damaged = static_cast<DiscState>(100); // no state of its own: the image is here
    for (const DiscState state : {DiscState::here, damaged, DiscState::none, DiscState::gone, DiscState::wrong, DiscState::own}) {
        wish.second_disc = [&](const FromDisc &) {
            asked++;
            SecondDisc disc{.state = state, .why = state == DiscState::wrong ? "This is the European version of Ape Escape 3." : ""};
            if (state == damaged)
                disc = {.state = DiscState::here, .damaged = {0}, .remarks = {"nothing of stage/asia_c comes"}};
            return disc;
        };
        if (state == DiscState::own) // of the disc in the game, and nobody asks for another one
            wish.release = "SCPS_150.96", asked = 0;
        const auto lines = lines_of(check_mods(wish, "json", folder.path / "cards", nullptr));
        const auto wanted = lines_of(content(argument("examples") / "check" / (std::string("good-japanese-disc-") + (state == damaged ? "damaged" : word_for(state)) + ".txt")));
        CHECK(lines.size() == 3 && wanted.size() == 3 && names_in(lines[0]) == names_in(wanted[0]) && text_in(lines[0], "disc") == text_in(wanted[0], "disc"));
        // The secondary-disc callback has answers, but we did not supply a map of the main game.
        CHECK(!lines[0].find("compared")->yes_or_no() && !wanted[0].find("compared")->yes_or_no());
        for (std::size_t i = 1; i < 3; i++) {
            const JsonText &from = *lines[i].find("from_disc"), &its = *wanted[i].find("from_disc");
            CHECK(names_in(lines[i]) == names_in(wanted[i]) && names_in(from) == names_in(its) && from.find("needed")->yes_or_no() == its.find("needed")->yes_or_no());
            for (const char *name : {"id", "state", "why", "changes"})
                same(name, text_in(lines[i], name), text_in(wanted[i], name));
            for (const char *name : {"disc", "what", "state"})
                same(name, text_in(from, name), text_in(its, name));
            same("the sentence", first_in(lines[i], "says"), first_in(wanted[i], "says"));
            CHECK(lines[i].find("says")->items().size() == wanted[i].find("says")->items().size() && lines[i].find("kinds")->items().empty());
        }
        agrees_with_a_start(wish, map);
        const std::string for_makers = check_mods(wish, "text", folder.path / "cards", nullptr);
        CHECK((for_makers.find("\n  For its maker: nothing of stage/asia_c comes\n") != for_makers.npos) == (state == damaged));
    }
    CHECK(asked == 0);
    folder.write("mods/must-have-places/mod.json", json_for("must-have-places")); // without the entry the line has no such field either
    folder.write("mods/more-places/mod.json", json_for("more-places", more + " }, \"needs\": [{ \"id\": \"golden-net\" }]"));
    wish.release = "SCES_536.42", wish.second_disc = nullptr;
    const auto lines = lines_of(check_mods(wish, "json", folder.path / "cards", nullptr));
    CHECK(!lines[2].find("from_disc") && text_in(*lines[1].find("from_disc"), "state") == "none" && lines[1].find("says")->items().size() == 1);
}

// The page has a table of the places with a fixed size that the game has for some files. A file with "some" in its name for the * gets the number of its line.
void places_on_the_page()
{
    std::ifstream in(argument("examples") / ".." / "FORMATS.md");
    std::string line;
    while (std::getline(in, line) && line != "| Files | Bytes, unpacked |") {
    }
    std::getline(in, line); // the one below the head
    int rows = 0;
    for (; std::getline(in, line) && line.starts_with("| "); rows++) {
        const std::size_t middle = line.find(" | ", 1);
        std::vector<std::uint32_t> sizes(1); // for all files of the line, or for each of them: "350,000 and 59,600". "no limit" is 0
        for (const char c : line.substr(middle)) {
            if (c >= '0' && c <= '9')
                sizes.back() = sizes.back() * 10 + static_cast<std::uint32_t>(c - '0');
            else if (c == 'a')
                sizes.push_back(0);
        }
        std::size_t files = 0;
        for (std::size_t from = line.find('`'), to = 0; from < middle; from = line.find('`', to + 1), files++) {
            to = line.find('`', from + 1);
            std::string file = (line.find("Japanese") < middle ? "debug/jp/" : "debug/us/") + line.substr(from + 1, to - from - 1);
            if (const std::size_t star = file.find('*'); star != file.npos)
                file.replace(star, 1, "some");
            const bool is_folder = file.ends_with('/');
            const Place place = place_for(file + (is_folder ? "some.pck.sz" : ""));
            same(file, std::to_string(place.size) + (place.is_for_folder ? " for all" : ""),
                 std::to_string(sizes[sizes.size() > 1 ? files : 0]) + (is_folder && sizes[0] ? " for all" : ""));
        }
        CHECK(files >= sizes.size());
    }
    CHECK(rows == 21);
}

void fits_the_game() // numbers and code: every reason that nobody knows without the game
{
    GameMap map = game_for_code();
    std::find_if(map.functions.begin(), map.functions.end(), [](const Function &f) { return f.address == 0x00100000; })->name = "func_00100000";
    *at<std::int32_t>(0x00200104) = 7;
    const Folder folder;
    const fs::path mods = folder.path / "mods";
    const auto value = [](const char *at, const char *was, const char *about) {
        return std::string("[{ \"at\": \"") + at + "\", \"kind\": \"s32\", \"was\": " + was + ", \"is\": 8, \"about\": \"" + about + "\" }]";
    };
    const std::vector<std::string> ids{"high", "low", "old", "needs-old", "closed", "other-disc",
                                       "wrong-number", "in-the-code", "damaged", "nothing-in-it", "too-new", "not-with-old"};
    for (const std::string &id : ids) {
        const std::string more = id == "needs-old" ? ", \"needs\": [{ \"id\": \"old\" }]" : id == "not-with-old" ? ", \"not_with\": [\"old\"]" : "";
        folder.write("mods/" + id + "/mod.json", json_for(id, more));
    }
    write_code(folder, "mods/high/code", "small_results.o", map); // takes the place of four functions
    folder.write("mods/high/values.json", value("00200104", "7", "how fast you fall"));
    write_code(folder, "mods/low/code", "loader_replaces.o", map); // of two of these
    folder.write("mods/low/values.json", value("00200104", "7", "falling"));
    folder.write("mods/old/code/around.o", content(argument("objects") / "around.o"));
    folder.write("mods/needs-old/files/a", "a");
    write_code(folder, "mods/closed/code", "closed.o", map);
    folder.write("mods/other-disc/code/SCPS_150.96/a.o", "a");
    folder.write("mods/other-disc/code/SCES_536.42/a.o", "a");
    folder.write("mods/wrong-number/values.json", value("00200104", "6", "falling"));
    folder.write("mods/in-the-code/values.json", value("00100130", "6", "falling"));
    write_code(folder, "mods/damaged/code", "around.o", map);
    folder.write("mods/damaged/code/around.o", content(argument("objects") / "around.o").substr(0, 200));
    folder.write("mods/nothing-in-it/code/README.txt", "a");
    folder.write("mods/too-new/code/a.o", "a");
    folder.write("mods/too-new/code/needs.json", "{ \"format\": 1, \"interface\": 9 }");
    folder.write("mods/not-with-old/files/a", "a");

    Wish wish{.on = true, .players = mods, .ours = folder.path / "ours", .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
    std::map<std::string, std::string> sums;
    for (const JsonText &line : lines_of(check_mods(wish, "json", "cards", &map)))
        if (line.find("id"))
            sums[text_in(line, "id")] = text_in(line, "code_sum");
    wish.allowed_code = sums;
    std::string list;
    for (const std::string &id : ids)
        list += "{ \"id\": \"" + id + "\", \"on\": true }, ";
    folder.write("mods/list.json", "{ \"format\": 1, \"mods\": [" + list + "] }");

    const auto lines = lines_of(check_mods(wish, "json", "cards", &map));
    const std::vector<std::string> wanted{
        "high, fits, : ",
        "low, fits, : The high takes the place of a part that it needs too, so it may do nothing.",
        "old, left out, older: It was made for an older version of the port and has to be built again.",
        "needs-old, left out, needs: It needs The old, which is left out.",
        "closed, left out, closed: It wants to change a part of the game that the port does itself (func_00100000).",
        "other-disc, left out, disc: Its program code is for the European and the Japanese disc, and yours is American.",
        "wrong-number, left out, value: It does not fit the American version: at 00200104 there is 7, not 6.",
        "in-the-code, left out, broken: values.json, line 1, column 10: at 00100130 there is code, and only numbers can be changed.",
        "damaged, left out, broken: code/around.o: it is cut off.",
        "nothing-in-it, left out, broken: There is no program code in its folder \"code\".",
        "too-new, left out, newer: It needs a newer version of the port.",
        "not-with-old, fits, : "}; // the other one does not run
    CHECK(lines.size() == wanted.size() + 1);
    for (std::size_t i = 0; i < wanted.size(); i++) {
        const JsonText &line = lines[i + 1];
        same("a line", text_in(line, "id") + ", " + text_in(line, "state") + ", " + text_in(line, "why") + ": " + first_in(line, "says"), wanted[i]);
        CHECK(line.find("says")->items().size() < 2); // the same sentence once, also about two functions
        CHECK(i == 0 || line.find("wins")->items().empty());
    }
    std::set<std::string> wins;
    for (const JsonText &win : lines[1].find("wins")->items())
        CHECK(wins.insert(text_in(win, "over") + ": " + text_in(win, "in")).second);
    CHECK((wins == std::set<std::string>{"low: how fast you fall", "low: the function func_00100030", "low: the function func_00100130"}));
    agrees_with_a_start(wish, map);

    // Without the game nobody knows any of that, so all of them fit but the one that does not go together with another
    for (const JsonText &line : lines_of(check_mods(wish, "json", "cards", nullptr)))
        if (line.find("id"))
            same(text_in(line, "id"), first_in(line, "says"),
                 text_in(line, "id") == "not-with-old" ? "It does not work together with The old, which is higher in the list." : "");
}

// What two mods have in common. Of more than three things of a kind two have a name, and the others are counted.
void in_common()
{
    GameMap map = game_for_code();
    const Folder folder;
    Wish wish{.on = true, .players = folder.path / "mods", .ours = folder.path / "ours", .single = {}, .without = {},
              .release = "SCUS_975.01", .port_version = "0.1.4"};
    const std::string texture = std::string(32, 'a') + "-64x64-t8";
    for (const std::string id : {"high", "low", "lowest"}) {
        const std::string its = "ours/" + id + "/";
        folder.write(its + "mod.json", json_for(id));
        std::vector<std::string> addresses{"00200100", "00200104", "00200108", "0020010C", "00200110", "00200114"};
        addresses.resize(id == "lowest" ? 3 : 6);
        std::string numbers;
        for (const std::string &address : addresses) {
            *at<std::int32_t>(static_cast<Address>(std::stoul(address, nullptr, 16))) = 0;
            numbers += "{ \"at\": \"" + address + "\", \"kind\": \"s32\", \"was\": 0, \"is\": 1 }, ";
            folder.write(its + "files/etc/" + address + ".txt", "a");
        }
        folder.write(its + "textures/" + texture + ".png", picture(id == "lowest" ? 63 : 64)); // that one has the wrong size, and says so
        folder.write(its + "values.json", "[" + numbers + "]");
        if (id != "lowest")
            write_code(folder, its + "code", "small_results.o", map); // takes the place of four functions
    }
    for (const JsonText &line : lines_of(check_mods(wish, "json", "cards", &map)))
        if (line.find("id"))
            wish.allowed_code[text_in(line, "id")] = text_in(line, "code_sum");
    folder.write("mods/list.json", R"({ "format": 1, "mods": [{ "id": "high", "on": true }, { "id": "low", "on": true }, { "id": "lowest", "on": true }] })");

    const auto lines = lines_of(check_mods(wish, "json", "cards", &map));
    CHECK(lines.size() == 4 && text_in(lines[1], "id") == "high");
    std::string wins;
    for (const JsonText &win : lines[1].find("wins")->items())
        wins += text_in(win, "over") + ": " + text_in(win, "in").substr(0, text_in(win, "in").find(" func_")) + "\n"; // which two functions does not matter
    same("the highest one wins", wins,
         "low: the file etc/00200100.txt\nlow: the file etc/00200104.txt\nlow: 4 more files\nlow: the texture " + texture + "\n"
         "lowest: the file etc/00200100.txt\nlowest: the file etc/00200104.txt\nlowest: the file etc/00200108.txt\nlowest: the texture " + texture + "\n"
         "low: the number at 00200100\nlow: the number at 00200104\nlow: 4 more numbers\n"
         "lowest: the number at 00200100\nlowest: the number at 00200104\nlowest: the number at 00200108\n"
         "low: the function\nlow: the function\nlow: 2 more functions\n");
    CHECK(lines[2].find("wins")->items().empty()); // what the two others have in common, the highest one gets
    CHECK(lines[2].find("says")->items().size() == 1 &&
          first_in(lines[2], "says") == "The high takes the place of a part that it needs too, so it may do nothing.");
    CHECK(lines[3].find("says")->items().size() == 1 &&
          first_in(lines[3], "says").ends_with("is not a whole number of times as large as its texture: 63x63 for 64x64."));
}

void fifty() // a page must not wait for them
{
    const Folder folder;
    const std::string good = picture(64);
    // Distinct contents catch a scan that reuses another mod's files with the same relative names.
    const auto texture = [&](int mod, int file) {
        return good + std::string(9'999, static_cast<char>(file)) + static_cast<char>(mod);
    };
    const auto name = [](int file) { return "textures/" + std::string(30, '0') + std::to_string(file) + "-64x64-t8.png"; };
    std::string list;
    for (int i = 0; i < 50; i++) {
        const std::string id = "mod-" + std::to_string(i), in = "mods/" + id + "/";
        folder.write(in + "mod.json", json_for(id, i ? ", \"needs\": [{ \"id\": \"mod-" + std::to_string(i - 1) + "\" }]" : ""));
        for (int file = 10; file < 50; file++)
            folder.write(in + name(file), texture(i, file));
        list += "{ \"id\": \"" + id + "\", \"on\": true }, ";
    }
    folder.write("mods/list.json", "{ \"format\": 1, \"mods\": [" + list + "] }");
    const Wish wish{.on = true, .players = folder.path / "mods", .ours = {}, .single = {}, .without = {}, .release = "SCUS_975.01", .port_version = "0.1.4"};
    const auto begin = GetTickCount64();
    const std::string answer = check_mods(wish, "json", folder.path / "cards", nullptr);
    const auto time = GetTickCount64() - begin;
    std::printf("50 mods with 2,050 files: %llu ms\n", static_cast<unsigned long long>(time));
    CHECK(std::count(answer.begin(), answer.end(), '\n') == 50 && answer.find("left out") == answer.npos && answer.find("its texture") == answer.npos);

    // Build the expected sums from the intended bytes after timing. In byte order mod.json comes first, then textures 10 to 49.
    const auto entry = [](const std::string &path, const std::string &bytes) {
        return path + '|' + std::to_string(bytes.size()) + '|' + sha256(bytes) + '\n';
    };
    std::map<std::string, std::string> expected;
    for (int i = 0; i < 50; i++) {
        const std::string id = "mod-" + std::to_string(i);
        const auto manifest = json_for(id, i ? ", \"needs\": [{ \"id\": \"mod-" + std::to_string(i - 1) + "\" }]" : "");
        std::string files = entry("mod.json", manifest);
        for (int file = 10; file < 50; file++)
            files += entry(name(file), texture(i, file));
        CHECK(std::count(files.begin(), files.end(), '\n') == 41);
        expected.emplace(id, sha256(files));
    }
    const auto lines = lines_of(answer);
    CHECK(expected.size() == 50 && lines.size() == 51 && !lines[0].find("id"));
    for (std::size_t i = 1; i < lines.size(); i++) {
        const auto &line = lines[i];
        CHECK(line.find("id") && line.find("state") && line.find("sum"));
        const auto mod = expected.find(text_in(line, "id"));
        CHECK(mod != expected.end() && text_in(line, "state") == "fits" && text_in(line, "sum") == mod->second);
        expected.erase(mod);
    }
    CHECK(expected.empty());
}

// The program itself, as the launcher and the makers of mods ask it. It opens no window and needs no disc.
void the_program()
{
    if (!arguments_.contains("program")) // this file can be built without it, and then another test does this
        return void(std::puts("nobody has named the program: not tried"));
    const Folder folder;
    const fs::path name = L"\u00e4 \u30b5\u30eb", play = folder.path / name, mods = play / "mods"; // letters that no language of Windows has together
    const fs::path program = folder.path / "port/the program.exe"; // a copy, because the mods that come with it lie beside it
    folder.write("port/mods/golden/mod.json", json_for("golden"));
    folder.write("port/manifest.json", R"({"files":[{"path":"mods/golden/mod.json"}]})");
    fs::copy_file(argument("program"), program);
    folder.write(name / "mods/one/mod.json", json_for("one", ", \"changes\": \"progress\""));
    folder.write(name / "mods/two/mod.json", json_for("two"));
    folder.write(name / "mods/list.json", R"({ "format": 1, "mods": [{ "id": "one", "on": true }] })");
    const auto ask = [&](const std::wstring &options) { // its result, and all that it says
        const std::wstring command = L"\"\"" + program.native() + L"\" --settings \"" + (play / "ae3-port.ini").native() + L"\" " + options + L" 2>&1\"";
        std::FILE *const out = _wpopen(command.c_str(), L"rb");
        CHECK(out);
        std::string text;
        for (int c; (c = std::getc(out)) != EOF;)
            text += static_cast<char>(c);
        return std::pair(_pclose(out), text);
    };
    const auto names_there = [](const fs::path &where) {
        std::set<std::string> names;
        for (const auto &one : fs::directory_iterator(where))
            names.insert(one.path().filename().string());
        return names;
    };

    const auto [result, text] = ask(L"--check-mods json");
    const auto lines = lines_of(text);
    CHECK(result == 0 && lines.size() == 4 && text_in(lines[0], "disc").empty() && text_in(lines[0], "cards") == "cards with mods");
    CHECK(text_in(lines[1], "id") == "one" && text_in(lines[1], "from") == "player" && text_in(lines[1], "state") == "fits");
    CHECK(text_in(lines[2], "id") == "golden" && text_in(lines[2], "from") == "port" && text_in(lines[3], "id") == "two");
    same("its folder", text_in(lines[1], "folder"), utf8(fs::path(mods / "one").make_preferred()));
    CHECK((names_there(play) == std::set<std::string>{"ae3-port.ini", "mods"} && names_there(mods) == std::set<std::string>{"list.json", "one", "two"}));
    // How a start would go changes nothing but the saves that it would use.
    for (const auto &[options, cards] : {std::pair(L"--mods off", "cards"), {L"--without one", "cards"}, {L"--without two,three", "cards with mods"}}) {
        const auto [other_result, other] = ask(options + std::wstring(L" --check-mods json"));
        CHECK(other_result == 0 && text_in(lines_of(other).at(0), "cards") == cards && other.substr(other.find('\n')) == text.substr(text.find('\n')));
    }
    const auto with_one = lines_of(ask(L"--mod \"" + (mods / "two").native() + L"/\" --check-mods json").second); // the slash does not matter
    CHECK(with_one.size() == 4 && text_in(with_one[1], "id") == "two");
    same("the folder without a slash", text_in(with_one[1], "folder"), utf8(fs::path(mods / "two").make_preferred()));

    const std::wstring nowhere = L"\"" + (play / "nowhere").native() + L"\" --check-mods json";
    for (const auto &[options, sentence] : {std::pair(L"--mods " + nowhere, "The folder behind --mods is not there: "),
                                            {L"--mod " + nowhere, "The folder behind --mod is not there: "},
                                            {L"--mod \"\" --check-mods json", "A folder has to stand behind --mod."},
                                            {L"--mod first --mod second --check-mods json", "Give --mod only once."},
                                            {L"--check-mods yaml", "Behind --check-mods stands \"json\" or \"text\"."}}) {
        const auto [bad, said] = ask(options);
        same("what is wrong", said.substr(0, std::string(sentence).size()), sentence);
        CHECK(bad == 1);
    }
    folder.write(name / "ae3-port.ini", "[mods]\nfolder = M\xFCll\n");
    const auto [bad, said] = ask(L"--check-mods json");
    same("no UTF-8", said, "The path \"M?ll\" in the settings is not UTF-8. ae3-port.ini has to be saved as UTF-8.\r\n");
    CHECK(bad == 1);
    fs::rename(program.parent_path() / "mods", folder.path / "gone");
    folder.write(name / "ae3-port.ini", "[mods]\nfolder = nowhere\n");
    CHECK(ask(L"--check-mods text").second.ends_with("There are no mods in " + utf8(play / "nowhere") + ".\r\n"));
    fs::rename(folder.path / "gone", program.parent_path() / "mods");
    folder.write(name / "ae3-port.ini", "[mods]\non = no\nfolder = others\n"); // which is not there yet, and that is no mistake
    CHECK(ask(L"--check-mods json").second.starts_with(R"({"format":1,)") && lines_of(ask(L"--check-mods json").second).size() == 2);
    fs::rename(mods, play / "others");
    const auto switched_off = lines_of(ask(L"--check-mods json").second);
    CHECK(switched_off.size() == 4 && text_in(switched_off[0], "cards") == "cards" && text_in(switched_off[1], "state") == "fits");

    // The archive brings a list with its own permission. Only the settings named on the command line can grant it.
    const std::string hash = "ddc0122df9fd074bcfbbea1221bdb751b9a936020c49a6cac19a60552409c3f9";
    folder.write(name / "mods/moon-jump/mod.json", json_for("moon-jump"));
    folder.write(name / "mods/moon-jump/code/a.o", "abc");
    folder.write(name / "mods/list.json", R"({"format":1,"mods":[{"id":"moon-jump","on":true,"code_allowed":")" + hash + R"("}]})");
    const auto moon = [&] { return lines_of(ask(L"--check-mods json").second).at(1); };
    folder.write(name / "ae3-port.ini", "");
    const auto from_zip = moon();
    CHECK(text_in(from_zip, "state") == "asks" && first_in(from_zip, "says") == "It has program code that you have not allowed yet.");
    CHECK(text_in(from_zip, "code_sum") == hash);
    folder.write(name / "ae3-port.ini", "[allowed code]\nmoon-jump = " + hash + "\n");
    CHECK(text_in(moon(), "state") == "fits");
    folder.write(name / "mods/moon-jump/code/a.o", "abd");
    const auto replaced = moon();
    CHECK(text_in(replaced, "state") == "asks" && first_in(replaced, "says") == "Its program code has changed since you allowed it.");
    CHECK(content(play / "ae3-port.ini") == "[allowed code]\nmoon-jump = " + hash + "\n");
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"nothing_there", nothing_there},
                      {"looks_at_each", looks_at_each},
                      {"all_examples", all_examples},
                      {"every_state", every_state},
                      {"fits_the_game", fits_the_game},
                      {"in_common", in_common},
                      {"fifty", fifty},
                      {"without_a_game", without_a_game},
                      {"japanese_disc", japanese_disc},
                      {"places_on_the_page", places_on_the_page},
                      {"the_program", the_program}});
}
