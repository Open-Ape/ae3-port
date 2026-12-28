// The files that a mod takes from the player's Japanese disc (mods::FromDisc, JapaneseDisc in program/regional_disc.h). Both discs are made up, so this
// program has a program/which_disc.cpp of its own. Which entries mod.json can have is in docs/mods/examples, and what a start says about them in
// mods_list_tests.cpp and mods_check_tests.cpp.
#include "made_up_disc.h"
#include "platform/settings.h"
#include "program/waiting.h"
#include "program/which_disc.h"

#include <zlib.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace {

std::map<std::string, std::uint32_t, std::less<>> sums; // of files on the made-up Japanese disc, as the program has some of the real one
std::atomic<bool> drive_sleeps; // as long as this is so, nobody gets to know anything about an image

struct Known { // the three releases, as the made-up images of this test have them
    Release us{american.data(), "the American version", false, 0, "", 0}, eu{european.data(), "the European version", true, 0, "", 0},
        jp{japanese.data(), "the Japanese version", false, 0, "", 0};
} known;

} // namespace

const Release *ae3::release_of(std::string_view program)
{
    for (const Release *const one : {&known.us, &known.eu, &known.jp})
        if (program == one->program)
            return one;
    return nullptr;
}

std::optional<std::uint32_t> ae3::sum_of_japanese(std::string_view path)
{
    const auto found = sums.find(path);
    return found == sums.end() ? std::nullopt : std::optional(found->second);
}

// The first sector of a made-up image has the name of its program.
std::string ae3::why_not_this_disc(const std::filesystem::path &file, std::string *program)
{
    while (drive_sleeps)
        Sleep(20);
    std::string name(11, '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(name.data(), 11))
        return "Windows cannot read this file. Another program may be using it, or the drive has a problem.";
    const Release *const release = release_of(name);
    if (!release)
        return "This is not the image of a disc. Choose the image of your own disc of Ape Escape 3: the American, the European or the Japanese version.";
    if (std::filesystem::file_size(file) < release->size)
        return "The image is not complete.";
    if (program)
        *program = name;
    return {};
}

namespace {

using Names = std::vector<std::string>;
using State = mods::DiscState;

std::string made(Release &release, std::string image) // it is that release from now on
{
    std::memcpy(image.data(), release.program, 11);
    release.size = image.size();
    release.index = static_cast<std::uint32_t>(crc32_z(0, reinterpret_cast<const Bytef *>(&image[data_bin * sector_size]), 2 * sector_size));
    return image;
}

struct Two : Game { // the disc in the game, and the Japanese one beside it
    JapaneseDisc japanese{"jp.iso", folder.path};
    Two(const Names &own, const std::string &second, mods::Disc which = mods::Disc::us) : Game(which, made(which == mods::Disc::eu ? known.eu : known.us, disc_with(own)))
    {
        folder.write("jp.iso", second);
    }
    void wants(const std::string &mod, const Names &files, const Names &without = {})
    {
        auto one = std::find_if(list.on.begin(), list.on.end(), [&](const mods::Mod &other) { return other.id == mod; });
        if (one == list.on.end()) {
            one = list.on.emplace(list.on.end());
            one->id = one->name = mod;
        }
        one->from_disc = mods::FromDisc{.files = files, .without = without, .what = "More of it"};
    }
    void choose() // as read_list() does it at a start
    {
        const mods::NamesOnDisc own = names_on(*image);
        for (mods::Mod &mod : list.on)
            if (mod.from_disc) {
                mod.from_disc->disc = japanese.look_for(*mod.from_disc, &own, list.disc.value());
                for (const std::string &remark : mod.from_disc->disc.remarks)
                    remarks.push_back(mod.id + ": " + remark);
            }
    }
    void begin()
    {
        choose();
        disc->add_files_of_mods(list, &japanese);
    }
    State state() const { return list.on.at(0).from_disc->disc.state; }
    bool has(const std::string &path) const // as ae3_has_file
    {
        return mods::can_be_opened(list.disc.value(), path, [&](const std::string &whole) { return disc->has_file(whole); });
    }
    Names remarks;
};

bool can_be_deleted(const std::filesystem::path &file) // nobody has it open
{
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle != INVALID_HANDLE_VALUE)
        CloseHandle(handle);
    return handle != INVALID_HANDLE_VALUE;
}

const std::string area = "stage/new_a/";

// A disc with one area that the other one does not have: 2 files as they are, one of them longer than a sector, and one that is packed
std::string with_area(const std::map<std::string, std::string> &others = {})
{
    std::map<std::string, std::string> contents{{"debug/jp/" + area + "long.dat", text(3 * sector_size + 100)}, {"debug/jp/" + area + "big.pck.sz", packed(text(300'000))}};
    for (const auto &[path, bytes] : others)
        contents[path] = bytes;
    return made(known.jp, disc_with({"debug/jp/stage/castle_a/a.luc", "debug/jp/stage/castle_a/z.luc", "debug/jp/" + area + "area.luc", "debug/jp/" + area + "big.pck.sz",
                                     "debug/jp/" + area + "long.dat", "debug/jp/" + area + "text.bin", "debug/jp/" + area + "deep/one.luc", "debug/jp/etc/single.dat",
                                     "debug/jp/etc/single.pck.sz"},
                                    contents));
}
const Names american_disc{"debug/us/stage/castle_a/a.luc", "debug/us/etc/other.dat"};

void what_comes()
{
    Two game(american_disc, with_area());
    const std::string own = content(game.folder.path / "disc.iso");
    game.wants("m", {"stage/new_a", "stage/castle_a", "etc/single.pck"}, {"stage/new_a/text.bin", "stage/new_a/deep"});
    CHECK(can_be_deleted(game.folder.path / "jp.iso"));
    game.begin();
    RegionalDisc &disc = *game.disc;
    CHECK(!can_be_deleted(game.folder.path / "jp.iso")); // as long as the game runs
    CHECK(file(disc, "debug/us/stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc" && file(disc, "debug/us/stage/new_a/long.dat") == text(3 * sector_size + 100));
    CHECK(file(disc, "debug/us/stage/new_a/big.pck.sz") == packed(text(300'000)) && file(disc, "debug/us/etc/single.pck.sz") == packed("debug/jp/etc/single.pck.sz"));
    CHECK(file(disc, "debug/us/stage/castle_a/z.luc") == "debug/jp/stage/castle_a/z.luc"); // new in a folder that both have
    for (const char *none : {"stage/castle_a/a.luc", "stage/new_a/text.bin", "stage/new_a/deep/one.luc", "etc/single.dat", "etc/other.dat"})
        CHECK(!disc.added_file("debug/us/" + std::string(none)));
    CHECK((names_in(disc, "debug/us/stage/new_a") == Names{"debug/us/stage/new_a/area.luc", "debug/us/stage/new_a/big.pck.sz", "debug/us/stage/new_a/long.dat"}));
    CHECK(game.has_told("Mod m: files from the Japanese disc: 5 (More of it)") && game.log().find(", new: ") == std::string::npos);
    CHECK((game.remarks == Names{"m: the disc in the game lacks debug/jp/stage/castle_a/z.luc, but it has the area, so what the Japanese disc adds there can change a "
                                 "finished place. Name only what the mod needs"}));
    std::string all(own.size(), 'x');
    CHECK(disc.read(0, game.image->sectors(), reinterpret_cast<std::uint8_t *>(all.data())) && all == own);

    const auto has = [&](const std::string &path) { return game.has(path); };
    CHECK(has("stage/new_a/area.luc") && has("stage/new_a/big.pck") && has("stage/new_a/big.pck.sz") && has("stage/castle_a/a.luc") && has("etc/other.dat"));
    for (const char *none : {"stage/new_a/text.bin", "stage/New_a/area.luc", "stage/new_a", "", "/", "etc/single.dat", "../us/etc/other.dat"})
        CHECK(!has(none));
    CHECK(game.log().find("the game wants stage/castle_a/a.luc") == std::string::npos);
}

// The game goes the same way as with a copy of these files in the mod: the same handles, sectors and sizes, in all languages
void the_same_as_a_copy()
{
    for (const auto which : {mods::Disc::us, mods::Disc::eu}) {
        const Names own = which == mods::Disc::us ? american_disc : Names{"debug/uk/stage/castle_a/a.luc", "debug/fr/etc/single.dat"};
        Two from_disc(own, with_area({{"debug/jp/etc/single.pck.sz", packed(text(5000))}}), which);
        from_disc.write("m", "files/etc/mine.pck", text(4000));
        from_disc.wants("m", {"stage", "etc"});
        from_disc.begin();
        Two copied(own, with_area(), which);
        copied.write("m", "files/etc/mine.pck", text(4000));
        const std::string second = content(from_disc.folder.path / "jp.iso");
        for (const char *path : {"stage/castle_a/z.luc", "stage/new_a/area.luc", "stage/new_a/text.bin", "stage/new_a/deep/one.luc"})
            copied.write("m", std::string("files/") + path, std::string("debug/jp/") + path);
        copied.write("m", "files/stage/new_a/long.dat", text(3 * sector_size + 100)), copied.write("m", "files/stage/new_a/big.pck.sz", packed(text(300'000)));
        copied.write("m", "files/etc/single.pck.sz", packed(text(5000)));
        if (which == mods::Disc::us)
            copied.write("m", "files/etc/single.dat", "debug/jp/etc/single.dat");
        copied.begin();
        CHECK(from_disc.disc->sectors() == copied.disc->sectors());
        int count = 0;
        for (std::int32_t handle = Outside::first_added_handle; copied.disc->added_file(handle) || from_disc.disc->added_file(handle); handle++, count++) {
            const auto a = from_disc.disc->added_file(handle), b = copied.disc->added_file(handle);
            CHECK(a && b && a->sector == b->sector && a->size == b->size && from_disc.disc->added_name(handle) == copied.disc->added_name(handle));
            CHECK(contents(*from_disc.disc, *a) == contents(*copied.disc, *b));
        }
        CHECK(count == (which == mods::Disc::us ? 9 : 8 * 5));
        for (const std::string language : {"us", "uk", "it"})
            CHECK(names_in(*from_disc.disc, "debug/" + language + "/stage/new_a") == names_in(*copied.disc, "debug/" + language + "/stage/new_a"));
        std::string a(std::size_t{copied.disc->sectors() - copied.image->sectors()} * sector_size, 'x'), b = a;
        CHECK(from_disc.disc->read(copied.image->sectors(), copied.disc->sectors() - copied.image->sectors(), reinterpret_cast<std::uint8_t *>(a.data())));
        CHECK(copied.disc->read(copied.image->sectors(), copied.disc->sectors() - copied.image->sectors(), reinterpret_cast<std::uint8_t *>(b.data())) && a == b);
    }
}

void five_languages()
{
    Two game({"debug/uk/stage/castle_a/a.luc", "debug/fr/etc/single.dat", "debug/uk/etc/other.dat"}, with_area(), mods::Disc::eu);
    game.wants("m", {"stage/new_a", "stage/castle_a/a.luc", "etc/single.dat", "etc/single.pck.sz"});
    game.begin();
    RegionalDisc &disc = *game.disc;
    const auto uk = disc.added_file("debug/uk/stage/new_a/area.luc");
    for (const std::string language : {"uk", "fr", "de", "es", "it"}) {
        const std::string root = "debug/" + language + "/";
        CHECK(file(disc, root + "stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc" && disc.added_file(root + "stage/new_a/area.luc")->sector == uk->sector);
        CHECK(file(disc, root + "etc/single.pck.sz").has_value());
        CHECK(!disc.added_file(root + "stage/castle_a/a.luc") && !disc.added_file(root + "etc/single.dat")); // one language has them, and that is the game's business
    }
    CHECK(game.has_told("Mod m: files from the Japanese disc: 6 (More of it)"));
    const auto has = [&](const std::string &path) { return game.has(path); };
    CHECK(has("stage/new_a/area.luc") && has("stage/castle_a/a.luc") && has("etc/single.pck")); // stages: the game looks in debug/uk alone
    CHECK(!has("etc/single.dat") && !has("etc/other.dat"));                                   // only one language has them, and the others look for them in vain
}

// The European disc has some files with the language in their names. The Japanese ones without it must not come into the finished places of that disc.
void names_with_a_language()
{
    Two game({"debug/uk/stage/new_a/text_uk.bin", "debug/fr/etc/single_fr.pck.sz", "debug/uk/etc/single_de.dat"}, with_area(), mods::Disc::eu);
    game.wants("m", {"stage/new_a/text.bin", "etc"});
    game.begin();
    CHECK(!game.disc->added_file("debug/uk/stage/new_a/text.bin") && !game.disc->added_file("debug/uk/etc/single.pck.sz"));
    CHECK(game.disc->added_file("debug/uk/etc/single.dat")); // that was not a file of the language in whose folder it lies
    const mods::NamesOnDisc own = names_on(*game.image);
    const mods::FromDisc all{.files = {"stage", "deep", "etc"}, .without = {}, .what = "All"};
    mods::NamesOnDisc japanese;
    for (const char *path : {"stage/new_a/text.bin", "stage/new_a/text", "stage/new_a/a.b/text", "etc/.bin", "deep"})
        japanese.add("debug/jp/" + std::string(path));
    CHECK((mods::brought_by(all, 0, japanese, own, mods::Disc::eu) == Names{"debug/jp/stage/new_a/a.b/text", "debug/jp/stage/new_a/text"}));
    CHECK(mods::brought_by(all, 0, japanese, own, mods::Disc::us).size() == 3 && mods::brought_by(all, 1, japanese, own, mods::Disc::eu).size() == 1);
    CHECK(mods::is_in_a_known_area("debug/jp/stage/new_a/a.luc", own, mods::Disc::eu) && !mods::is_in_a_known_area("debug/jp/stage/new_b/a.luc", own, mods::Disc::eu));
    CHECK(!mods::is_in_a_known_area("debug/jp/etc/a.luc", own, mods::Disc::eu) && !mods::is_in_a_known_area("debug/jp/stage/a.luc", own, mods::Disc::eu));
}

void who_wins()
{
    Two game(american_disc, with_area());
    game.wants("high", {"Stage/New_A/area.luc", "stage/new_a/nothing.luc"}, {"stage/new_a/no.bin"}); // capitals do not matter
    game.wants("low", {"stage/new_a", "stage/new_a"});
    game.write("lowest", "files/stage/new_a/long.dat", "of a mod");         // a file of a mod lies over one from the disc, also of a lower mod
    game.write("lowest", "files/stage/NEW_A/big.pck", text(10'000));        // and is packed as that one
    game.write("lowest", "files/stage/castle_a/a.luc", "in place");
    game.begin();
    RegionalDisc &disc = *game.disc;
    CHECK(file(disc, "debug/us/stage/new_a/long.dat") == "of a mod" && file(disc, "debug/us/stage/new_a/big.pck.sz") == packed(text(10'000)));
    CHECK(file(disc, "debug/us/stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc" && names_in(disc, "debug/us/stage/new_a").size() == 4);
    CHECK(game.has_told("Mod high: files from the Japanese disc: 1 (More of it)") && game.has_told("Mod low: files from the Japanese disc: 5 (More of it)")); // each what it has
    CHECK(game.has_told("Mod lowest: files in place of those of the disc: 1, new files: 2"));
    CHECK((game.remarks == Names{"high: the Japanese disc has no stage/new_a/nothing.luc", "high: the Japanese disc has no stage/new_a/no.bin, which stands behind \"without\""}));
}

// A file of a mod lies over one from the Japanese disc and is broken: then the game gets the one from the disc, as with the disc that is in the game
void a_broken_file_over_it()
{
    for (const auto which : {mods::Disc::us, mods::Disc::eu})
        for (const bool is_high : {false, true})
            for (const std::string &bad : {std::string("no packed file") + std::string(900, 'x'), std::string(), packed(text(5000)).substr(0, 900), std::string("\0\0\0\x7F....", 8)}) {
                const std::string language = which == mods::Disc::eu ? "de" : "us";
                Two game(which == mods::Disc::us ? american_disc : Names{"debug/uk/stage/castle_a/a.luc"}, with_area(), which);
                if (is_high)
                    game.write("reskin", "files/stage/new_a/big.pck.sz", bad);
                game.wants("m", {"stage/new_a"});
                if (!is_high)
                    game.write("reskin", "files/stage/new_a/big.pck.sz", bad);
                game.begin();
                const std::string root = "debug/" + language + "/stage/new_a";
                CHECK(file(*game.disc, root + "/big.pck.sz") == packed(text(300'000)) && file(*game.disc, root + "/area.luc") == "debug/jp/stage/new_a/area.luc");
                CHECK(game.has("stage/new_a/big.pck") && game.has("stage/new_a/area.luc") && names_in(*game.disc, root).size() == 4);
                CHECK(game.log().find("Mod reskin: ") != std::string::npos && game.log().find("big.pck.sz is left out, because ") != std::string::npos);
            }
    // In one language only, and one that is right: it counts, and in the other languages the one from the disc
    Two game({"debug/uk/stage/castle_a/a.luc"}, with_area(), mods::Disc::eu);
    game.wants("m", {"stage/new_a"});
    game.write("reskin", "files.fr/stage/new_a/big.pck.sz", packed(text(700)));
    game.begin();
    CHECK(file(*game.disc, "debug/fr/stage/new_a/big.pck.sz") == packed(text(700)) && file(*game.disc, "debug/uk/stage/new_a/big.pck.sz") == packed(text(300'000)));
}

void nothing_comes()
{
    // No mod asks for the disc: nobody opens it, and the log has no line about it
    {
        Two game(american_disc, with_area());
        game.write("m", "files/etc/other.dat", "mine");
        game.begin();
        CHECK(can_be_deleted(game.folder.path / "jp.iso") && game.log().find("Japanese") == std::string::npos && file(*game.disc, "debug/us/etc/other.dat") == "mine");
    }
    const auto start = [](const std::function<void(Two &)> &before) {
        auto game = std::make_unique<Two>(american_disc, with_area());
        game->wants("m", {"stage/new_a"});
        before(*game);
        game->begin();
        CHECK(!game->disc->added_file("debug/us/stage/new_a/area.luc") && game->disc->sectors() == game->image->sectors());
        CHECK(!game->disc->has_file("debug/us/stage/new_a/area.luc") && game->disc->has_file("debug/us/etc/other.dat"));
        return game;
    };
    {
        const auto game = start([](Two &two) { two.japanese = JapaneseDisc("", two.folder.path); });
        CHECK(game->state() == State::none && game->has_told("Mod m: no files from the Japanese disc (More of it). No image of the Japanese disc is chosen. Its place is "
                                                             "jp_disc in ae3-port.ini."));
    }
    {
        const auto game = start([](Two &two) { std::filesystem::remove(two.folder.path / "jp.iso"); });
        CHECK(game->state() == State::gone && game->has_told("Mod m: no files from the Japanese disc (More of it). The image of the Japanese disc cannot be found."));
    }
    { // ae3-port.ini was saved in the alphabet of Windows, and the path has a letter that is no UTF-8 then
        const auto game = start([](Two &two) { two.japanese = JapaneseDisc("b\xFC""cher/jp.iso", two.folder.path); });
        const std::string why = "Nobody can read the path behind jp_disc in ae3-port.ini. The file has to be saved as UTF-8.";
        CHECK(game->state() == State::wrong && game->list.on[0].from_disc->disc.why == why);
        platform::Settings settings;
        settings.tape30 = "jp", settings.jp_disc = "b\xFC""cher/jp.iso";
        CHECK(refused([&] { RegionalDisc(*game->image, settings, game->folder.path); }) == why);
        CHECK(refused([&] { game->japanese.image(); }) == why);
    }
    const auto wrong = [&](const std::string &why, const std::function<void(Two &)> &before) {
        const auto game = start(before);
        CHECK(game->state() == State::wrong && game->list.on[0].from_disc->disc.why == why && can_be_deleted(game->folder.path / "jp.iso"));
        CHECK(game->has_told("Mod m: no files from the Japanese disc (More of it). The chosen image of the Japanese disc cannot be used. " + why));
    };
    wrong("This is the American version.", [](Two &two) { two.folder.write("jp.iso", content(two.folder.path / "disc.iso")); });
    wrong("This is not the image of a disc.", [](Two &two) { two.folder.write("jp.iso", text(100'000)); });
    wrong("The image is not complete.", [](Two &two) { two.folder.write("jp.iso", content(two.folder.path / "jp.iso").substr(0, 200'000)); });
    wrong("Windows cannot read this file. Another program may be using it, or the drive has a problem.", [](Two &two) { two.folder.write("jp.iso", ""); });
    const std::string damaged = "The files on it are not as expected. Make the image again from your disc.";
    std::mt19937 random(5);
    for (int i = 0; i < 40; i++) // a table of files that says something else at any place
        wrong(damaged, [&](Two &two) {
            std::string image = content(two.folder.path / "jp.iso");
            char &one = image[data_bin * sector_size + (i < 32 ? static_cast<std::size_t>(i) : random() % (2 * sector_size))];
            one = static_cast<char>(one ^ (1 << random() % 8));
            two.folder.write("jp.iso", image);
        });
    wrong(damaged, [](Two &two) {
        std::string image = content(two.folder.path / "jp.iso");
        image[20 * sector_size + 33] = 'X'; // no DATA.BIN
        two.folder.write("jp.iso", image);
    });

    // The Japanese disc is the one in the game
    Two game({"debug/jp/a"}, with_area(), mods::Disc::jp);
    game.wants("m", {"stage/new_a"});
    game.list.on[0].from_disc->disc.state = State::own;
    game.disc->add_files_of_mods(game.list, &game.japanese);
    CHECK(game.disc->sectors() == game.image->sectors() && can_be_deleted(game.folder.path / "jp.iso"));
    CHECK(game.has_told("Mod m: the Japanese disc is the one in the game, so nothing is added (More of it)"));
}

// All of a folder is left out if a part of it is damaged, because the game would stop in half an area
void damaged_files()
{
    const std::string good = packed(text(50'000));
    std::string other = good;
    other[other.size() - 1] = static_cast<char>(other[other.size() - 1] ^ 1); // its sum is wrong
    std::string huge = good;
    put(huge, 0, 0x7FFFFFFF);
    const std::string line = "nothing of stage/new_a comes from the Japanese disc, because debug/jp/stage/new_a/big.pck.sz is damaged there. Make the image again from your disc";
    for (const std::string &bad : {other, good.substr(0, 20'000), text(5000), std::string("123"), huge, std::string(500, '\0')}) {
        Two game(american_disc, with_area({{"debug/jp/" + area + "big.pck.sz", bad}}));
        game.wants("m", {"stage/new_a", "etc/single.dat"});
        game.begin();
        CHECK(game.disc->added_in("debug/us/stage/new_a").empty() && !game.disc->has_file("debug/us/stage/new_a/area.luc"));
        CHECK(file(*game.disc, "debug/us/etc/single.dat") == "debug/jp/etc/single.dat");
        CHECK(game.remarks == Names{"m: " + line} && game.list.on[0].from_disc->disc.damaged == std::vector<std::size_t>{0});
        CHECK(game.has_told("Mod m: files from the Japanese disc: 1 (More of it)"));
    }
    // Others that want the same folder, or a part of it, do not bring half of it back, in whatever order they stand
    const std::string image = with_area({{"debug/jp/" + area + "big.pck.sz", other}});
    const std::vector<std::vector<Names>> wishes{{{"stage/new_a/big.pck", "stage/new_a"}}, {{"stage/new_a"}, {"stage/new_a/big.pck"}}, {{"stage/new_a/big.pck.sz"}, {"stage/new_a"}},
                                                 {{"stage/new_a/area.luc", "Stage/New_A"}}, {{"stage/new_a/area.luc"}, {"stage/new_a"}}, {{"stage"}, {"stage/new_a"}},
                                                 {{"stage/new_a"}, {"stage/new_a/deep"}}};
    for (const auto &all : wishes) {
        Two game(american_disc, image);
        for (std::size_t i = 0; i < all.size(); i++)
            game.wants(std::string(1, static_cast<char>('a' + i)), all[i]);
        game.begin();
        CHECK(game.disc->added_in("debug/us/stage/new_a").empty() && !game.has("stage/new_a/area.luc") && !game.has("stage/new_a/big.pck") && !game.has("stage/new_a/deep/one.luc"));
    }
    // Who leaves the damaged one out gets the others
    Two rest(american_disc, image);
    rest.wants("m", {"stage/new_a"}, {"stage/new_a/big.pck"});
    rest.begin();
    CHECK(rest.has("stage/new_a/area.luc") && !rest.has("stage/new_a/big.pck") && rest.remarks.empty());

    // A file that is not packed says nothing about itself. The program knows the sums of those that only this disc has.
    const std::string name = "debug/jp/" + area + "long.dat", whole = text(3 * sector_size + 100);
    sums[name] = static_cast<std::uint32_t>(crc32_z(0, reinterpret_cast<const Bytef *>(whole.data()), whole.size()));
    for (const std::string &bad : {std::string(whole.size(), '\0'), whole.substr(0, whole.size() - 1) + "\1", whole}) {
        Two game(american_disc, with_area({{name, bad}}));
        game.wants("m", {"stage/new_a"});
        game.begin();
        CHECK(game.has("stage/new_a/area.luc") == (bad == whole) && game.remarks.empty() == (bad == whole));
    }
    sums.clear();
}

void a_bad_place()
{
    Two game(american_disc, with_area());
    game.wants("first", {"stage/new_a"});
    game.wants("second", {"etc/single.pck"});
    const auto image = content(game.folder.path / "jp.iso");
    const auto at = image.find(packed("debug/jp/etc/single.pck.sz"));
    CHECK(at != image.npos);
    const Away bad(game.folder.path / "jp.iso", static_cast<DWORD>(at));
    game.begin();
    CHECK(game.state() == State::here && game.list.on[1].from_disc->disc.state == State::gone);
    CHECK(game.has("stage/new_a/area.luc"));
}

// The page Mods looks through the image while the game has it open. Behind that the game still waits for the drive until the player closes the window.
void the_page_looks_into_it()
{
    for (const bool is_away : {false, true}) { // while the page looks
        Two game(american_disc, with_area());
        game.wants("m", {"stage/new_a"});
        game.begin();
        std::atomic<bool> closed = false;
        game.disc->wait_until_it_is_back([&] { return closed.load(); });
        {
            const auto away = is_away ? std::make_unique<Away>(game.folder.path / "jp.iso") : nullptr;
            game.wants("other", {"etc/single.pck.sz"}); // nobody has looked through this one yet
            game.choose();
            CHECK(game.list.on[1].from_disc->disc.state == (is_away ? State::gone : State::here));
        }
        CHECK(file(*game.disc, "debug/us/stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc");
        const Away gone(game.folder.path / "jp.iso");
        std::thread player([&] {
            Sleep(1200);
            closed = true;
        });
        const auto before = GetTickCount64();
        CHECK(refused([&] { file(*game.disc, "debug/us/stage/new_a/long.dat"); }) == "the window has been closed");
        CHECK(GetTickCount64() - before >= 1000);
        player.join();
    }
}

void the_drive_is_away()
{
    Two game(american_disc, with_area());
    game.wants("m", {"stage/new_a"});
    game.begin();
    std::atomic<bool> closed = false;
    game.disc->wait_until_it_is_back([&] { return closed.load(); });
    auto away = std::make_unique<Away>(game.folder.path / "jp.iso");
    std::string said;
    std::thread other([&] {
        Sleep(1300);
        said = Waiting::sentence();
        away.reset();
    });
    CHECK(file(*game.disc, "debug/us/stage/new_a/long.dat") == text(3 * sector_size + 100));
    other.join();
    CHECK(said.starts_with("The image of the disc cannot be read:\n") && said.ends_with("jp.iso\n\nThe game goes on as soon as it is there again."));
    CHECK(Waiting::lasts() == 0 && game.log().find("The image of the disc cannot be read. The game waits until it is there again: ") != std::string::npos);
    game.choose(); // opening Mods checks files on the same image while the game is using it
    const Away gone(game.folder.path / "jp.iso"); // until the player has had enough
    std::thread player([&] {
        Sleep(700);
        closed = true;
    });
    CHECK(refused([&] { file(*game.disc, "debug/us/stage/new_a/area.luc"); }) == "the window has been closed");
    player.join();
}

void away_while_it_starts()
{
    { // between the first look and the one at the files
        Two game(american_disc, with_area());
        game.write("m", "files/etc/other.dat", "mine");
        game.wants("m", {"stage/new_a"});
        CHECK(game.japanese.look().state == State::here);
        const Away away(game.folder.path / "jp.iso");
        const auto before = GetTickCount64();
        game.begin();
        CHECK(GetTickCount64() - before < 7500 && game.state() == State::gone && !game.disc->has_file("debug/us/stage/new_a/area.luc"));
        CHECK(file(*game.disc, "debug/us/etc/other.dat") == "mine");
        CHECK(game.has_told("Mod m: no files from the Japanese disc (More of it). The image of the Japanese disc cannot be read, because its drive does not answer."));
    }
    // Behind that: the files are there, and the game waits when it needs one
    Two game(american_disc, with_area());
    game.wants("m", {"stage/new_a"});
    game.choose();
    auto away = std::make_unique<Away>(game.folder.path / "jp.iso");
    game.disc->add_files_of_mods(game.list, &game.japanese);
    CHECK(game.has("stage/new_a/area.luc"));
    game.disc->wait_until_it_is_back([] { return false; });
    std::thread other([&] {
        Sleep(700);
        away.reset();
    });
    CHECK(file(*game.disc, "debug/us/stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc");
    other.join();
}

// A computer in the network that is off: Windows waits for it for twenty seconds, and the start must not
void a_drive_that_does_not_answer()
{
    Two game(american_disc, with_area());
    game.wants("m", {"stage/new_a"});
    game.japanese = JapaneseDisc("jp.iso", game.folder.path, std::chrono::milliseconds(300));
    drive_sleeps = true;
    game.begin(); // and does not wait until the drive is back
    CHECK(game.state() == State::gone && !game.has("stage/new_a/area.luc"));
    CHECK(game.has_told("Mod m: no files from the Japanese disc (More of it). The image of the Japanese disc cannot be read, because its drive does not answer."));
    JapaneseDisc patient("jp.iso", game.folder.path, std::chrono::minutes(1)); // it only had to wake up
    std::thread other([] {
        Sleep(300);
        drive_sleeps = false; // and whoever still looks for the first one has nothing of him any more
    });
    CHECK(patient.look().state == State::here);
    other.join();
}

// While the game waits for the image, somebody puts another file in its place
void another_image_in_its_place()
{
    Two game(american_disc, with_area());
    game.wants("m", {"stage/new_a"});
    game.begin();
    const auto image = game.folder.path / "jp.iso";
    CHECK(refused([&] { std::filesystem::rename(image, game.folder.path / "other.iso"); }) != ""); // while it is open nobody can
    game.disc->wait_until_it_is_back([] { return false; });
    auto away = std::make_unique<Away>(image);
    std::thread other([&] {
        Sleep(700);
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        const HANDLE handle = CreateFileW(image.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(handle != INVALID_HANDLE_VALUE && SetFileTime(handle, nullptr, nullptr, &now)); // for the program that is another file
        CloseHandle(handle);
        away.reset();
    });
    CHECK(refused([&] { file(*game.disc, "debug/us/stage/new_a/area.luc"); }).starts_with("The image of the disc has changed while the game was running: "));
    other.join();
}

void a_slow_drive() // each read is short, and nothing is read twice that the game does not ask for twice
{
    Two game(american_disc, with_area());
    game.wants("m", {"stage/new_a"});
    game.begin();
    const auto added = game.disc->added_file("debug/us/stage/new_a/long.dat");
    std::string one(sector_size, 'x'), whole;
    for (std::uint32_t sector = 0; sector < 4; sector++) {
        game.disc->expect(added->sector + sector, 1);
        CHECK(game.disc->read(added->sector + sector, 1, reinterpret_cast<std::uint8_t *>(one.data())));
        whole += one;
    }
    CHECK(whole.substr(0, added->size) == text(3 * sector_size + 100) && whole.find_first_not_of('\0', added->size) == whole.npos);
}

// The settings take something from the Japanese disc as well: a film. Then both use the same open image, and without it the game does not start, as before
void with_regional_content()
{
    const std::string film = "debug/us/movie/new_rc4.str", its_film = "debug/jp/movie/new_rc4.str";
    const std::string second = made(known.jp, disc_with({"debug/jp/stage/new_a/area.luc", its_film}, {{its_film, text(5000)}}));
    platform::Settings settings;
    settings.tape30 = "jp", settings.jp_disc = "jp.iso";
    Two game({film, "debug/us/etc/other.dat"}, second);
    game.wants("m", {"stage/new_a", "movie"});
    game.choose();
    const auto image = game.japanese.image();
    const long users = image.use_count();
    RegionalDisc both(*game.image, settings, game.folder.path, &game.japanese);
    CHECK(image.use_count() == users + 1);
    const std::uint32_t before = both.sectors();
    both.add_files_of_mods(game.list, &game.japanese);
    CHECK(image.use_count() == users + 1 && before > game.image->sectors() && file(both, "debug/us/stage/new_a/area.luc") == "debug/jp/stage/new_a/area.luc");
    CHECK(!both.added_file(film)); // the disc in the game has one, and which one that is the settings say
    std::string its(5000 / sector_size * sector_size, 'x');
    CHECK(both.read(game.image->sectors(), 2, reinterpret_cast<std::uint8_t *>(its.data())) && its == text(5000).substr(0, its.size()));

    // The settings alone: the one who asks first opens it
    JapaneseDisc unasked("jp.iso", game.folder.path);
    RegionalDisc alone(*game.image, settings, game.folder.path, &unasked);
    CHECK(alone.sectors() == before && unasked.image().use_count() == 3 && unasked.look().state == State::here);

    std::filesystem::path elsewhere = game.folder.path / "nowhere";
    JapaneseDisc missing("jp.iso", elsewhere);
    CHECK(missing.look().state == State::gone);
    CHECK(refused([&] { RegionalDisc(*game.image, settings, elsewhere, &missing); }).starts_with("The image of the Japanese disc, from which your settings take something, cannot be used:\n"));
    // Something from the European disc, and that is not there: as before too, whatever the Japanese one is
    settings.tape30 = "us", settings.ratchet = "uk", settings.pal_disc = "eu.iso";
    CHECK(refused([&] { RegionalDisc(*game.image, settings, game.folder.path, &game.japanese); }).starts_with("The image of the European disc, from which your settings"));
}

void a_hundred_thousand_names()
{
    mods::NamesOnDisc japanese, own;
    own.add("debug/us/stage/a/x.luc");
    for (int i = 0; i < 100'000; i++)
        japanese.add("debug/jp/stage/a/" + std::to_string(i) + ".luc");
    mods::List list;
    list.disc = mods::Disc::us;
    mods::Mod &mod = list.on.emplace_back();
    mod.id = mod.name = "m";
    mod.from_disc = mods::FromDisc{.files = {"stage"}, .without = {}, .what = "All", .disc = {State::here}};
    for (int i = 0; i < 1000; i++)
        mod.from_disc->without.push_back("stage/a/" + std::to_string(i) + ".luc");
    Names remarks;
    const auto before = GetTickCount64();
    const auto files = mods::files_of(list, own, remarks, &japanese);
    CHECK(files.size() == 99'000 && remarks.empty() && std::is_sorted(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.path < b.path; }));
    CHECK(GetTickCount64() - before < 10'000);
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"what_comes", what_comes}, {"the_same_as_a_copy", the_same_as_a_copy}, {"five_languages", five_languages}, {"names_with_a_language", names_with_a_language},
                      {"who_wins", who_wins}, {"a_broken_file_over_it", a_broken_file_over_it},
                      {"nothing_comes", nothing_comes}, {"damaged_files", damaged_files}, {"a_bad_place", a_bad_place}, {"the_drive_is_away", the_drive_is_away},
                      {"the_page_looks_into_it", the_page_looks_into_it}, {"away_while_it_starts", away_while_it_starts}, {"a_slow_drive", a_slow_drive},
                      {"a_drive_that_does_not_answer", a_drive_that_does_not_answer}, {"another_image_in_its_place", another_image_in_its_place},
                      {"with_regional_content", with_regional_content},
                      {"a_hundred_thousand_names", a_hundred_thousand_names}});
}
