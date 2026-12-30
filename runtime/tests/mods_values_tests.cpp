// Numbers of the game that mods change before it runs (mods/values.h). docs/mods/examples/values has the files, and what a made-up game has in its
// memory.
#include "log.h"
#include "mods/mod_json.h"
#include "mods/values.h"
#include "mods_tests.h"

#include <cstring>
#include <sstream>

using namespace ae3;
using namespace ae3::mods;

namespace {

constexpr Address data = 0x0062A000, nothing = 0x0062B000; // where the code ends, and from where on this version of the game has nothing

std::uint32_t size_of(const std::string &kind) { return kind.ends_with("8") ? 1 : kind.ends_with("16") ? 2 : 4; }
void put(const std::string &kind, Address where, double number)
{
    const float real = static_cast<float>(number);
    const std::int64_t whole = kind == "f32" ? 0 : static_cast<std::int64_t>(number);
    std::memcpy(at(where), kind == "f32" ? static_cast<const void *>(&real) : &whole, size_of(kind));
}
double get(const std::string &kind, Address where)
{
    std::int64_t whole = 0;
    if (kind == "f32")
        return *at<float>(where);
    std::memcpy(&whole, at(where), size_of(kind));
    const std::int64_t above = std::int64_t{1} << (8 * size_of(kind));
    return static_cast<double>(kind[0] == 's' && whole >= above / 2 ? whole - above : whole);
}

// The numbers of memory.txt, `further` on in the memory
GameMap made_up_game(const std::string &release = "SCUS_975.01", std::int64_t further = 0)
{
    static const GameMap tiny = load_tiny_game();
    GameMap map = tiny;
    Function last = map.functions.front();
    last.address = (static_cast<Address>(data + further) & ~0xFFFu) - 16; // in the last page with code
    map.functions.push_back(last);
    map.sort();
    map.places.release = release;
    map.places.data = {{data, further}, {nothing, std::nullopt}};
    map.places.code = {{ram.start, 0}};
    std::memset(at(data + further - 0x1000), 0xEE, 0x3000);
    std::ifstream in(argument("examples") / "values/memory.txt");
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string first, kind;
        words >> first >> kind;
        const auto moved = [&](const std::string &address) {
            return static_cast<Address>(std::stoul(address, nullptr, 16) + static_cast<std::uint64_t>(further));
        };
        if (first == "calculation") {
            std::string end;
            words >> end;
            map.constants.push_back({moved(kind), moved(end)});
        } else if (first != "#") {
            Address where = moved(first);
            for (double number; words >> number; where += size_of(kind))
                put(kind, where, number);
        }
    }
    CHECK(map.constants.size() == 1);
    return map;
}

// With the settings that the examples want. `discs`: for which versions mod.json says that it is
Mod moon_jump(const Folder &folder, const std::string &values, const std::string &id = "moon-jump",
              const std::string &discs = R"(["us", "eu", "jp"])")
{
    folder.write(id + "/mod.json", R"({ "format": 1, "name": "A mod", "version": "1.0.0", "game": "ape-escape-3", "id": ")" + id + R"(", "discs": )" +
                                       discs + " }");
    folder.write(id + "/values.json", values);
    Mod mod;
    mod.id = mod.name = id, mod.folder = folder.path / id, mod.has_values = true;
    mod.discs = read_mod_json(mod.folder).discs;
    using enum Setting::Kind;
    mod.settings = {{"extra", tick, 0, 0, 0, {}, false},
                    {"height", choice, 0, 0, 0, {"low", "high", "moon"}, std::string("high")},
                    {"fall", number, 0.1, 1, 0.1, {}, 0.5},
                    {"speed", number, 0, 1000, 0.5, {}, 2.5}};
    return mod;
}

List list_with(std::vector<Mod> mods, std::optional<Disc> disc = Disc::us)
{
    List list;
    list.disc = disc;
    list.on = std::move(mods);
    return list;
}

std::string sentence(const std::optional<Misfit> &misfit) { return misfit ? word_for(misfit->why) + (": " + misfit->sentence) : ""; }

// What a file with this one entry gives, without its place
std::string answer(const std::string &entry, const GameMap &map)
{
    const Folder folder;
    std::string all = sentence(look_at_values(moon_jump(folder, "[" + entry + "]"), map));
    const std::string place = "broken: values.json, line 1, column ";
    if (all.starts_with(place))
        all = all.substr(all.find(": ", place.size()) + 2);
    return all;
}

void no_numbers()
{
    const GameMap map = made_up_game();
    const Folder folder;
    Mod mod = moon_jump(folder, "nonsense");
    mod.has_values = false;
    CHECK(!look_at_values(mod, map) && !look_at_values(mod) && wins_of_values(list_with({mod})).empty());
    write_values(list_with({mod}), map);
    CHECK(get("f32", 0x0062A0F0) == 1);
}

void all_examples() // the table in docs/mods/examples/values/README.md, on each disc: only its name in the sentences differs
{
    const Folder folder;
    struct {
        const char *release, *name;
        std::int64_t further;
    } versions[] = {{"SCUS_975.01", "American", 0}, {"SCES_536.42", "European", 0x350}, {"SCPS_150.96", "Japanese", -0x10470}};
    for (const auto &version : versions)
        for (const auto &row : examples("values")) {
            const std::string file = row[0].substr(row[0].find('/') + 1);
            const bool american = version.further == 0;
            if (!american && (file == "good-everything.json" || file == "good-only-for-another-disc.json"))
                continue; // they say something else about the other discs
            const GameMap map = made_up_game(version.release, version.further);
            const Mod mod = moon_jump(folder, content(argument("examples") / row[0]));
            const auto misfit = look_at_values(mod, map);
            std::string wanted = row[2].empty() ? "" : row[2] + ": " + row[3];
            if (const auto name = wanted.find("American"); name != wanted.npos)
                wanted.replace(name, 8, version.name);
            if (sentence(misfit) != wanted)
                std::fprintf(stderr, "%s, %s: %s\n", version.name, row[0].c_str(), sentence(misfit).c_str());
            CHECK(sentence(misfit) == wanted && (row[1] == "fits") == !misfit);
            const bool needs_the_game = row[3].find(" there is code") != row[3].npos || row[3].find("calculation") != row[3].npos;
            CHECK(!look_at_values(mod) == (!misfit || misfit->why == Why::value || needs_the_game));
            if (misfit)
                continue;
            write_values(list_with({mod}, disc_of(version.release)), map);
            const GameMap before = map;
            std::istringstream all(row[4]);
            for (std::string numbers; std::getline(all, numbers, ',');) {
                std::istringstream words(numbers);
                std::string address, kind;
                words >> address >> kind;
                Address where = static_cast<Address>(std::stoul(address, nullptr, 16) + static_cast<std::uint64_t>(version.further));
                for (double number; words >> number; where += size_of(kind))
                    CHECK(get(kind, where) == (kind == "f32" ? static_cast<float>(number) : number));
            }
        }
}

void other_discs() // was, discs and places are those of the disc that runs
{
    const std::string file = R"([{ "at": "0062A104", "kind": "f32", "was": { "us": 1.0, "eu": 1.5 }, "is": 2, "discs": ["us", "eu"] },
                                 { "at": "0062A0FC", "kind": "u8", "was": 1, "is": 9, "discs": ["jp", "jp"] }])";
    const Folder folder;
    const Mod mod = moon_jump(folder, file);
    const GameMap european = made_up_game("SCES_536.42", 0x350);
    CHECK(sentence(look_at_values(mod, european)) == "value: It does not fit the European version: at 0062A104 there is 1, not 1.5.");
    put("f32", 0x0062A104 + 0x350, 1.5);
    CHECK(!look_at_values(mod, european));
    write_values(list_with({mod}, Disc::eu), european);
    CHECK(get("f32", 0x0062A104 + 0x350) == 2 && get("u8", 0x0062A0FC + 0x350) == 1);
    const GameMap japanese = made_up_game("SCPS_150.96", -0x10470);
    CHECK(!look_at_values(mod, japanese));
    write_values(list_with({mod}, Disc::jp), japanese);
    CHECK(get("f32", 0x0062A104 - 0x10470) == 1 && get("u8", 0x0062A0FC - 0x10470) == 9);

    // The code of the American version is code everywhere, also where this version has nothing like it. And its last page can begin earlier here.
    GameMap moved = made_up_game("SCES_536.42", 0x350);
    moved.places.code = {{ram.start, std::nullopt}};
    CHECK(answer(R"({ "at": "00100100", "kind": "u8", "was": 1, "is": 2 })", moved) == "at 00100100 there is code, and only numbers can be changed.");
    CHECK(answer(R"({ "at": "0062A110", "kind": "f32", "was": 90, "is": 2 })", moved) ==
          "the number at 0062A110 is part of a calculation, and changing that needs program code.");

    // Without `discs` an entry is for all that the mod is for. Its maker may have the American disc alone, and has to see there what is missing for
    // another one.
    const std::string two = R"([{ "at": "0062A104", "kind": "f32", "was": { "us": 1, "jp": 1 }, "is": 2 }])";
    const Mod for_all = moon_jump(folder, two), for_two = moon_jump(folder, two, "for-two", R"(["jp", "us"])");
    const std::string missing = "broken: values.json, line 1, column 44: \"eu\" is missing.";
    CHECK(sentence(look_at_values(for_all, moved)) == missing && sentence(look_at_values(for_all)) == missing && !look_at_values(for_two));
    const GameMap american = made_up_game();
    CHECK(sentence(look_at_values(for_all, american)) == missing && !look_at_values(for_two, american));
}

void every_kind()
{
    const GameMap map = made_up_game();
    const Folder folder;
    struct {
        const char *kind, *was, *is;
    } good[] = {{"u8", "0", "255"}, {"s8", "-128", "127"}, {"s8", "127", "-1"}, {"u16", "65535", "0"}, {"s16", "-32768", "32767"}, {"s16", "1", "-2"},
                {"u32", "4294967295", "2147483648"}, {"s32", "-2147483648", "2147483647"}, {"s32", "-1", "1e3"}, {"f32", "0.1", "-0.3"},
                {"f32", "3.4028235e+38", "1e-30"}, {"f32", "-3.4028235e+38", "3.4028234663852886e+38"}};
    for (const auto &one : good) {
        const Address where = 0x0062A200;
        std::memset(at(where - 4), 0x55, 12);
        put(one.kind, where, std::stod(one.was));
        const std::string numbers = std::string(R"(", "was": )") + one.was + R"(, "is": )" + one.is;
        const Mod mod = moon_jump(folder, std::string(R"([{ "at": "0062A200", "kind": ")") + one.kind + numbers + " }]");
        CHECK(sentence(look_at_values(mod, map)).empty());
        write_values(list_with({mod}), map);
        const double wanted = std::stod(one.is);
        CHECK(get(one.kind, where) == (std::string(one.kind) == "f32" ? static_cast<float>(wanted) : wanted));
        for (Address other = where - 4; other < where + 8; other++) // and nothing beside it
            CHECK((other >= where && other < where + size_of(one.kind)) || *at(other) == 0x55);
    }
    const auto entry = [](const std::string &kind, const std::string &was, const std::string &is) {
        return "{ \"at\": \"0062A200\", \"kind\": \"" + kind + "\", \"was\": " + was + ", \"is\": " + is + " }";
    };
    CHECK(answer(entry("s8", "-129", "0"), map) == "an s8 is a whole number from -128 to 127.");
    CHECK(answer(entry("u16", "0", "65536"), map) == "a u16 is a whole number from 0 to 65535.");
    CHECK(answer(entry("s16", "0", "32768"), map) == "an s16 is a whole number from -32768 to 32767.");
    CHECK(answer(entry("u32", "0", "-1"), map) == "a u32 is a whole number from 0 to 4294967295.");
    CHECK(answer(entry("s32", "2147483648", "0"), map) == "an s32 is a whole number from -2147483648 to 2147483647.");
    CHECK(answer(entry("f32", "0", "3.5e38"), map) == "an f32 is a number from -3.4028235e+38 to 3.4028235e+38.");

    // How a number looks in the sentence. The console has some that a PC does not know: they are shown as their bits
    const std::string fits_not = "value: It does not fit the American version: at 0062A200 there is ";
    const auto there = [&](std::uint32_t bits, const std::string &kind) {
        *at<std::uint32_t>(0x0062A200) = bits;
        const std::string all = answer(entry(kind, "42", "42"), map);
        CHECK(all.starts_with(fits_not) && all.ends_with(", not 42."));
        return all.substr(fits_not.size(), all.size() - fits_not.size() - 9);
    };
    CHECK(there(0x40866666, "f32") == "4.2" && there(0x3F800000, "f32") == "1");
    CHECK(there(0x80000000, "f32") == "-0" && there(0x47C35000, "f32") == "100000");
    CHECK(there(0x7F7FFFFF, "f32") == "3.4028235e+38" && there(1, "f32") == "1e-45");
    CHECK(there(0x7FFFFFFF, "f32") == "0x7FFFFFFF" && there(0xFF800001, "f32") == "0xFF800001");
    CHECK(there(0xFFFFFFFE, "s32") == "-2" && there(0xFFFFFFFE, "u32") == "4294967294" && there(0xFFFFFFFE, "s16") == "-2");
    CHECK(there(0xFFFFFFFE, "u8") == "254" && there(0x80, "s8") == "-128");
    *at<std::uint32_t>(0x0062A200) = 0x80000000; // -0 is 0
    CHECK(answer(entry("f32", "0", "1"), map).empty() && answer(entry("u32", "0", "1"), map) == fits_not + "2147483648, not 0.");
}

void settings_in_numbers()
{
    const GameMap map = made_up_game();
    const Folder folder;
    const auto written = [&](const std::string &kind, const std::string &is, const std::function<void(Mod &)> &choose) {
        std::memset(at(0x0062A200), 0, 8);
        Mod mod = moon_jump(folder, "[{ \"at\": \"0062A200\", \"kind\": \"" + kind + "\", \"was\": 0, \"is\": " + is + " }]");
        choose(mod);
        const std::string complaint = sentence(look_at_values(mod, map));
        if (!complaint.empty())
            std::fprintf(stderr, "%s\n", complaint.c_str());
        CHECK(complaint.empty());
        write_values(list_with({mod}), map);
        return get(kind, 0x0062A200);
    };
    const auto number = [](double from, double to, double value) {
        return [=](Mod &mod) { mod.settings[3].from = from, mod.settings[3].to = to, mod.settings[3].value = value; };
    };
    CHECK(written("f32", R"("$speed")", number(0, 1000, 2.5)) == 2.5 && written("s16", R"("$speed")", number(-5, 5, -2.5)) == -3);
    CHECK(written("u8", R"("$speed")", number(-0.4, 255.4, 0.5)) == 1);
    CHECK(written("u8", R"("$speed")", number(-0.4, 255.4, -0.4)) == 0 && written("s8", R"("$speed")", number(-128.4, 5, -128.4)) == -128);
    CHECK(answer(R"({ "at": "0062A200", "kind": "s8", "was": 0, "is": "$speed" })", map) ==
          "an s8 is a whole number from -128 to 127, and the setting speed goes from 0 to 1000.");
    for (const bool yes : {false, true}) {
        const auto tick = [&](Mod &mod) { mod.settings[0].value = yes; };
        CHECK(written("u8", R"("$extra")", tick) == yes && written("f32", R"("$extra")", tick) == yes);
        CHECK(written("s16", R"({ "$extra": { "yes": -7, "no": [4] } })", tick) == (yes ? -7 : 4));
    }
    for (const auto &[choice, value] : {std::pair<std::string, double>{"low", 1}, {"high", 2.5}, {"moon", -3}}) {
        const auto chosen = [&](Mod &mod) { mod.settings[1].value = choice; };
        CHECK(written("f32", R"({ "$height": { "low": 1, "high": 2.5, "moon": -3, "sun": "nobody knows this one" } })", chosen) == value);
    }
}

void broken_files() // beside those in the examples
{
    const GameMap map = made_up_game();
    const auto with = [](const std::string &rest) { return R"({ "at": "0062A0F0", "kind": "f32", )" + rest + " }"; };
    const std::string is = R"("is": 2)", was = R"("was": 1)", calculation = " is part of a calculation, and changing that needs program code.";
    const std::string one_line = "this has to be one line of at most 80 characters.";
    const std::string twice = "there is an entry for this number already.";
    struct {
        std::string entry, sentence;
    } all[] = {
        {"5", "an object in { } has to stand here."},
        {R"({ "kind": "f32", "was": 1, "is": 2 })", "\"at\" is missing."},
        {R"({ "at": 6463728, "kind": "f32", "was": 1, "is": 2 })", "a text in quotes has to stand here."},
        {R"({ "at": "+062A0F0", "kind": "f32", "was": 1, "is": 2 })", "an address has eight hexadecimal digits."},
        {R"({ "at": "0x62A0F0", "kind": "f32", "was": 1, "is": 2 })", "an address has eight hexadecimal digits."},
        {R"({ "at": "00062A0F0", "kind": "f32", "was": 1, "is": 2 })", "an address has eight hexadecimal digits."},
        {R"({ "at": "0062A0F0", "was": 1, "is": 2 })", "\"kind\" is missing."},
        {R"({ "at": "0062A0F1", "kind": "u16", "was": 1, "is": 2 })", "the address of a number of 2 bytes is a multiple of 2."},
        {with(was), "\"is\" is missing."},
        {with(R"("was": [], "is": [])"), "a number has to stand here."},
        {with(R"("was": "1", "is": 2)"), "a number has to stand here."},
        {with(R"("was": { "eu": 1 }, "is": 2)"), "\"us\" is missing."},
        {with(R"("was": {}, "is": 2)"), "\"us\" is missing."},
        {with(R"("was": { "us": 1, "eu": "x" }, "is": 2)"), "a number has to stand here."},
        {with(R"("was": { "us": 1, "eu": [1, 2] }, "is": 2)"), "each version has to have as many numbers as the others."},
        {with(R"("was": 1, "is": [2, 3])"), "there has to be one number, as in \"was\"."},
        {with(R"("was": { "us": 1, "eu": 1 }, "is": 2, "discs": ["us", "jp"])"), "\"jp\" is missing."}, // its maker may have the American disc alone
        {with(R"("was": { "usa": 1 }, "is": 2, "discs": ["jp"])"), "\"jp\" is missing."},
        {with(R"("was": [1, 2], "is": "$fall")"), "there have to be as many numbers as in \"was\", which are 2."},
        {with(R"("was": [1, 2], "is": { "$extra": { "yes": [1, 2], "no": 3 } })"), "there have to be as many numbers as in \"was\", which are 2."},
        {with(R"("was": 1, "is": null)"), "a number has to stand here."},
        {with(R"("was": 1, "is": "fall")"), "a number has to stand here, or $ and the key of a setting."},
        {with(R"("was": 1, "is": "$")"), "a number has to stand here, or $ and the key of a setting."},
        {with(R"("was": 1, "is": "$fall\nand more")"), "a number has to stand here, or $ and the key of a setting."},
        {with(R"("was": 1, "is": {})"), "only $ and the key of one setting can stand here."},
        {with(R"("was": 1, "is": { "$extra": { "yes": 1, "no": 2 }, "$fall": 1 })"), "only $ and the key of one setting can stand here."},
        {with(R"("was": 1, "is": { "$fall": 3 })"), "the setting fall is a number. Here $fall alone has to stand."},
        {with(R"("was": 1, "is": { "$extra": 3 })"), "an object in { } has to stand here."},
        {with(R"("was": 1, "is": { "$extra": { "yes": 1 } })"), "the number for no is missing."},
        // Also if another one is chosen
        {with(R"("was": 1, "is": { "$height": { "low": 1, "high": 2, "moon": "far" } })"), "a number has to stand here."},
        {with(was + ", " + is + R"(, "about": 5)"), "a text in quotes has to stand here."},
        {with(was + ", " + is + R"(, "about": "how fast\nyou fall")"), one_line},
        {with(was + ", " + is + R"(, "about": "how fast \u202E you fall")"), one_line}, // what turns the direction of writing
        {with(was + ", " + is + ", \"about\": \"" + std::string(81, 'a') + "\""), one_line},
        {with(was + ", " + is + R"(, "discs": "us")"), "a list in [ ] has to stand here."},
        {with(was + ", " + is + R"(, "discs": [])"), "one of us, eu and jp has to stand here at least."},
        {with(was + ", " + is + R"(, "discs": ["us", "US"])"), "this has to be us, eu or jp."},
        {with(was + ", " + is) + R"(, { "at": "0062A0F3", "kind": "u8", "was": 0, "is": 0 })", twice},
        {with(was + ", " + is) + R"(, { "at": "0062A0EC", "kind": "u8", "was": [0, 0, 0, 0, 0], "is": [0, 0, 0, 0, 0] })", twice},
        {with(was + ", " + is + R"(, "discs": ["jp"])") + ", " + with(was + ", " + is + R"(, "discs": ["us", "jp"])"), twice},
        {R"({ "at": "0062A10C", "kind": "f32", "was": [4.2, 90], "is": [4.2, 90] })", "the number at 0062A110" + calculation},
        {R"({ "at": "0062A112", "kind": "u8", "was": 1, "is": 2 })", "the number at 0062A112" + calculation},
        {R"({ "at": "00100000", "kind": "u32", "was": 1, "is": 2 })", "at 00100000 there is code, and only numbers can be changed."},
        {R"({ "at": "00629FFC", "kind": "u32", "was": 1, "is": 2 })", "at 00629FFC there is code, and only numbers can be changed."},
    };
    for (const auto &one : all) {
        const std::string said = answer(one.entry, map);
        if (said != one.sentence)
            std::fprintf(stderr, "%s\n  gives: %s\n", one.entry.c_str(), said.c_str());
        CHECK(said == one.sentence);
    }
    // Nothing is there: outside of the memory, and also where an address would begin again from 0
    for (const std::string address : {"00000000", "000FFFF4", "01FFFFF8", "02000000", "20100000", "70000000", "FFFFFFFC"})
        CHECK(answer("{ \"at\": \"" + address + "\", \"kind\": \"u32\", \"was\": [0, 0, 0], \"is\": [0, 0, 0] }", map) ==
              "value: It does not fit the American version, which has nothing at " + address + ".");
    std::string long_enough; // characters, not bytes
    for (int i = 0; i < 80; i++)
        long_enough += "\xC3\xB6";
    CHECK(answer(with(was + ", " + is + ", \"about\": \"" + long_enough + "\""), map).empty());
    // The two of them for different discs are no mistake
    CHECK(answer(with(was + ", " + is + R"(, "discs": ["jp"])") + ", " + with(was + ", " + is + R"(, "discs": ["us", "eu"])"), map).empty());
    const std::string close_beside_it = R"(, { "at": "0062A0EF", "kind": "u8", "was": 238, "is": 0 },)"
                                        R"( { "at": "0062A0F4", "kind": "s16", "was": 10, "is": 0 })";
    CHECK(answer(with(was + ", " + is) + close_beside_it, map).empty());

    const Folder folder;
    Mod mod = moon_jump(folder, std::string(1024 * 1024 + 1, ' '));
    CHECK(sentence(look_at_values(mod, map)) == "broken: values.json: it is larger than 1 MB.");
    std::filesystem::remove(mod.folder / "values.json");
    CHECK(sentence(look_at_values(mod, map)) == "broken: values.json: it cannot be read." && wins_of_values(list_with({mod, mod})).empty());
}

void only_on_the_disc() // the program file has 0x210 bytes from 0062A000 on. Behind them it wants room for variables, and the game clears that
{
    const GameMap map = made_up_game();
    std::string file(0x100 + 0x210, '\0');
    const auto put_into_it = [&](std::size_t place, std::initializer_list<std::uint32_t> numbers) {
        std::memcpy(file.data() + place, numbers.begin(), 4 * numbers.size());
    };
    // A program for the PlayStation 2 with one segment
    put_into_it(0, {0x464C457F, 0x00010101, 0, 0, 0x00080002, 1, data, 52, 0, 0, 0x00200034, 0x00280001, 0});
    put_into_it(52, {1, 0x100, data, data, 0x210, 0x1000, 7, 0x100});
    load_program("SCUS_975.01", file);
    CHECK(contents_of_program().start == data && contents_of_program().end == data + 0x210);
    const auto one = [&](const std::string &address, const std::string &kind) {
        return answer("{ \"at\": \"" + address + "\", \"kind\": \"" + kind + "\", \"was\": 0, \"is\": 1 }", map);
    };
    const std::string later = " is not on the disc: the game makes it while it runs, and changing that needs program code.";
    CHECK(one("0062A20C", "f32").empty() && one("0062A20F", "u8").empty() && one("0062A000", "u32").empty());
    CHECK(one("0062A210", "u8") == "the number at 0062A210" + later && one("0062AFFC", "f32") == "the number at 0062AFFC" + later);
    CHECK(answer(R"({ "at": "0062A20C", "kind": "s16", "was": [0, 0, 0], "is": [1, 1, 1] })", map) == "the number at 0062A210" + later);
    CHECK(one("0062B000", "u8") == "value: It does not fit the American version, which has nothing at 0062B000.");
    CHECK(one("0062A110", "f32").find("calculation") != std::string::npos);
}

void order_of_mods() // the higher one wins, number by number
{
    const GameMap map = made_up_game();
    const Folder folder;
    const Mod high = moon_jump(folder, R"([{ "at": "0062A0F6", "kind": "s16", "was": 20, "is": 77, "about": "the middle one" }])", "high");
    const Mod low = moon_jump(folder, R"([{ "at": "0062A0F4", "kind": "s16", "was": [10, 20, 30], "is": [1, 2, 3] }])", "low");
    const Mod lowest = moon_jump(folder, R"([{ "at": "0062A0F4", "kind": "u32", "was": 1310730, "is": 0 },
                                             { "at": "0062A0F0", "kind": "f32", "was": 1, "is": 8 }])", "lowest");
    const List list = list_with({high, low, lowest});
    for (const Mod &mod : list.on)
        CHECK(!look_at_values(mod, map)); // all of them before the first one has written
    write_values(list, map);
    CHECK(get("s16", 0x0062A0F4) == 1 && get("s16", 0x0062A0F6) == 77 && get("s16", 0x0062A0F8) == 3 && get("f32", 0x0062A0F0) == 8);

    const auto wins = wins_of_values(list);
    CHECK(wins.size() == 3 && wins[0].mod == "high" && wins[0].over == "low" && wins[0].in == "the middle one");
    CHECK(wins[1].mod == "low" && wins[1].over == "lowest" && wins[1].in == "the number at 0062A0F4");
    CHECK(wins[2].mod == "high" && wins[2].over == "lowest" && wins[2].in == "the middle one");
}

void wins()
{
    const Folder folder;
    const std::string number = R"({ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 2)";
    const auto of = [&](const std::string &high, const std::string &low, std::optional<Disc> disc) {
        std::string all;
        const Mod first = moon_jump(folder, "[" + high + "]", "high"), second = moon_jump(folder, "[" + low + "]", "low");
        for (const Win &win : wins_of_values(list_with({first, second}, disc)))
            all += win.mod + " over " + win.over + " in " + win.in + "; ";
        return all;
    };
    CHECK(of(number + "}", number + "}", Disc::us) == "high over low in the number at 0062A0F0; ");
    // Only the lower one says what it is about
    CHECK(of(number + "}", number + R"(, "about": "how fast you fall" })", Disc::us) == "high over low in how fast you fall; ");
    CHECK(of(number + R"(, "about": "falling" })", number + R"(, "about": "how fast you fall" })", {}) == "high over low in falling; ");
    CHECK(of(number + R"(, "discs": ["us"] })", number + R"(, "discs": ["eu"] })", {}).empty());
    CHECK(of(number + R"(, "discs": ["us"] })", number + "}", Disc::eu).empty());
    CHECK(of(number + R"(, "discs": ["us"] })", number + "}", {}) == "high over low in the number at 0062A0F0; ");
    const std::string entry = "[" + number + "}]"; // two mods that no disc can have together
    CHECK(wins_of_values(list_with({moon_jump(folder, entry, "high", R"(["us"])"), moon_jump(folder, entry, "low", R"(["eu", "jp"])")}, {})).empty());
    CHECK(of("nonsense", number + "}", Disc::us).empty() && of(number + "}", "nonsense", Disc::us).empty());
    CHECK(of(R"({ "at": "0062A0F0", "kind": "u16", "was": [0, 0, 0, 0], "is": [1, 1, 1, 1], "about": "many" })",
             number + R"(}, { "at": "0062A0F4", "kind": "u16", "was": 0, "is": 0 })", Disc::us) == "high over low in many; "); // once
    CHECK(of(R"({ "at": "0062A0F0", "kind": "u32", "was": [0, 0], "is": [1, 1] })", R"({ "at": "0062A0F7", "kind": "u8", "was": 0, "is": 0 })",
             Disc::us) == "high over low in the number at 0062A0F4; ");
}

void changed_since() // a directly constructed list still checks each whole file before writing
{
    const GameMap map = made_up_game();
    const Folder folder;
    const std::string good = R"({ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 2, "colour": 3 })";
    open_log(folder.path / "log.txt");
    write_values(list_with({moon_jump(folder, "[" + good + "]")}), map);
    CHECK(get("f32", 0x0062A0F0) == 2);
    put("f32", 0x0062A0F0, 1);
    for (const std::string second : {R"({ "at": "00100000", "kind": "u8", "was": 0, "is": 0 })",
                                     R"({ "at": "FFFFFFFC", "kind": "u32", "was": 0, "is": 0 })", "nonsense"}) {
        write_values(list_with({moon_jump(folder, "[" + good + ", " + second + "]")}), map);
        CHECK(get("f32", 0x0062A0F0) == 1);
    }
    const std::string log = content(folder.path / "log.txt");
    const auto says = [&](const std::string &sentence) { return log.find("Mod moon-jump" + sentence) != log.npos; };
    CHECK(says(" changes 1 number of the game") && says(": values.json, line 1, column 66: nobody knows the entry \"colour\""));
    CHECK(says(": its numbers are not used. values.json, line 1, column 79: at 00100000 there is code, and only numbers can be changed"));
    CHECK(says(": its numbers are not used. values.json: this version of the game has nothing at FFFFFFFC"));
    CHECK(says(": its numbers are not used. values.json, line 1, column 71: a value has to stand here"));
}

void checked_at_start() // the same selection and comparison as at start, with time to edit the files before the game runs
{
    const GameMap map = made_up_game();
    const Folder folder;
    const std::string good = R"([{ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 2 }])";
    const std::string changed = R"([{ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 9 }])";
    const auto values = "moon-jump/values.json";
    Wish wish;
    wish.players = folder.path / "players";
    wish.ours = folder.path / "ours";
    wish.single = folder.path / "moon-jump";
    wish.release = "SCUS_975.01";
    wish.port_version = "0.1.4";
    const auto select = [&] {
        moon_jump(folder, good);
        List list = read_list(wish);
        CHECK(list.on.size() == 1 && list.left_out.empty() && !list.on.front().sum.empty());
        return list;
    };
    const auto compare = [&](List &list) {
        finish_choice(list, [&](const Mod &mod) { return look_at_values(mod, map); });
    };
    for (const std::string &later : std::vector<std::string>{
             changed, R"([{ "at": "0062A0F0", "kind": "f32", "was": 8, "is": 2 }])",
             R"([{ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 5, "discs": ["eu"] }])",
             R"([{ "at": "0062A0F4", "kind": "s16", "was": 10, "is": 37 }])", "nonsense"}) {
        List list = select();
        const std::string recorded = for_the_recording(list);
        CHECK(!recorded.empty());
        compare(list);
        CHECK(list.on.size() == 1 && list.left_out.empty());
        folder.write(values, later);
        write_values(list, map);
        CHECK(get("f32", 0x0062A0F0) == 2 && get("s16", 0x0062A0F4) == 10 && for_the_recording(list) == recorded);
        put("f32", 0x0062A0F0, 1);
    }

    // The default discs belong to the selected description even if it is edited before the comparison.
    for (bool before : {true, false}) {
        List pinned = select();
        if (before)
            moon_jump(folder, good, "moon-jump", R"(["eu"])");
        compare(pinned);
        CHECK(pinned.on.size() == 1 && pinned.left_out.empty());
        if (before)
            CHECK(std::filesystem::remove(wish.single / "values.json"));
        else
            moon_jump(folder, good, "moon-jump", R"(["eu"])");
        write_values(pinned, map);
        CHECK(get("f32", 0x0062A0F0) == 2);
        put("f32", 0x0062A0F0, 1);
    }

    // Earlier edits must not produce a plan under somebody else's sum, or leave a dependent mod on.
    List early = select();
    Mod &other = early.on.emplace_back();
    other.id = other.name = "needs-it";
    other.needs.push_back({"moon-jump", ""});
    folder.write(values, changed); // same size
    compare(early);
    CHECK(early.on.empty() && early.left_out.size() == 2 && early.left_out[0].because.why == Why::broken &&
          early.left_out[1].because.why == Why::needs);
    write_values(early, map);
    CHECK(get("f32", 0x0062A0F0) == 1);

    // Change the description between discovery and computing the mod's sum.
    moon_jump(folder, good);
    const Candidates edited = find_candidates(wish, [&](const Candidate &) {
        moon_jump(folder, good, "moon-jump", R"(["eu"])");
        return true;
    });
    CHECK(edited.all.size() == 1 && edited.all[0].misfit && edited.all[0].misfit->why == Why::broken);
}

void remarks() // about entries that nobody knows, for makers
{
    const Folder folder;
    const std::string entry = R"({ "at": "0062A0F0", "kind": "f32", "was": 1, "is": 2)";
    const auto of = [&](const std::string &file) { return remarks_about_values(moon_jump(folder, file)); };
    CHECK(of("[" + entry + " }]").empty() && of("nonsense").empty() && of("{}").empty());
    const auto two = of("[" + entry + R"(, "disc": ["us"] },)" "\n" + entry + R"(, "a \n strange \u202E one": 5, "about": "" }])");
    CHECK(two.size() == 2 && two[0] == "values.json, line 1, column 64: nobody knows the entry \"disc\"");
    CHECK(two[1] == "values.json, line 2, column 82: nobody knows the entry \"a ? strange ? one\"");
    std::string many;
    for (int i = 0; i < 50; i++)
        many += ", \"unknown " + std::to_string(i) + "\": 1";
    CHECK(of("[" + entry + many + " }]").size() == 10);
    Mod mod = moon_jump(folder, "[" + entry + many + " }]");
    mod.has_values = false;
    CHECK(remarks_about_values(mod).empty());
}

void damaged_files() // whatever a file holds, there is a sentence or it fits, and nothing outside of the data changes
{
    const GameMap map = made_up_game();
    const Folder folder;
    const std::string whole = content(argument("examples") / "values/good-everything.json");
    std::mt19937 random(7);
    int good = 0, broken = 0;
    const std::string code(at<const char>(data - 0x1000), 0x1000);
    for (int i = 0; i < 300; i++) {
        std::string bytes = whole;
        for (unsigned changes = 1 + random() % 2; changes; changes--) {
            const std::size_t place = random() % bytes.size();
            switch (random() % 4) {
            case 0: bytes[place] = static_cast<char>(random()); break;
            case 1: bytes.erase(place, 1 + random() % 30); break;
            case 2: bytes[place] = "0123456789-.eE\"[]{},:$"[random() % 22]; break;
            case 3: bytes.insert(place, bytes.substr(random() % bytes.size(), random() % 40)); break;
            }
        }
        const Mod mod = moon_jump(folder, bytes);
        const auto misfit = look_at_values(mod, map);
        (misfit ? broken : good)++;
        CHECK(!misfit || (misfit->sentence.ends_with(".") && misfit->sentence.size() < 200));
        CHECK(!misfit || misfit->why == Why::broken || misfit->why == Why::value);
        look_at_values(mod);
        wins_of_values(list_with({mod, mod}));
        write_values(list_with({mod}), map);
        CHECK(std::memcmp(code.data(), at(data - 0x1000), code.size()) == 0);
        made_up_game();
    }
    CHECK(good && broken > 200);
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"no_numbers", no_numbers}, {"all_examples", all_examples}, {"other_discs", other_discs}, {"every_kind", every_kind},
                      {"settings_in_numbers", settings_in_numbers}, {"broken_files", broken_files}, {"order_of_mods", order_of_mods},
                      {"wins", wins}, {"changed_since", changed_since}, {"checked_at_start", checked_at_start}, {"damaged_files", damaged_files},
                      {"only_on_the_disc", only_on_the_disc}, {"remarks", remarks}});
}
