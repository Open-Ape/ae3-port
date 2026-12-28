// The files of mods behind the end of the disc, as the game's disc service gets them (program/files_of_mods.h, program/regional_disc.h). The disc is made up.
// With us=, eu= and jp= in front, each with the image of that disc, the case real_discs also goes through these: nobody has them but their owners.
#include "made_up_disc.h"
#include "platform/settings.h"
#include "program/waiting.h"

#include <winioctl.h>

#include <atomic>
#include <thread>

namespace {

using Names = std::vector<std::string>;

void files_over_the_disc()
{
    Game game({"debug/us/etc/ui.pck.sz", "debug/us/etc/long.dat", "debug/us/stage/castle_a/a.luc", "debug/us/stage/castle_a/b.luc"});
    const std::uint32_t end = game.disc->sectors();
    const auto long_one = text(300'000), new_one = text(sector_size * 2), low_one = text(500, 'n');
    game.write("high", "files/etc/long.dat", long_one); // much longer than the one of the disc
    game.write("high", "files/stage/castle_a/c.luc", new_one);
    game.write("low", "files/stage/castle_a/aa.luc", low_one);
    game.write("low", "files/stage/castle_a/a.luc", "in place");
    game.write("low", "files/etc/long.dat", "nobody gets this");
    game.write("low", "files/stage/my_area/start.luc", "new area");
    game.begin();

    RegionalDisc &disc = *game.disc;
    CHECK(file(disc, "debug/us/etc/long.dat") == long_one && file(disc, "debug/us/stage/castle_a/c.luc") == new_one);
    CHECK(file(disc, "debug/us/stage/castle_a/aa.luc") == low_one && file(disc, "debug/us/stage/castle_a/a.luc") == "in place");
    CHECK(file(disc, "debug/us/stage/my_area/start.luc") == "new area");
    for (const char *none : {"debug/us/stage/castle_a/b.luc", "debug/us/etc/ui.pck.sz", "debug/us/Etc/long.dat", "/debug/us/etc/long.dat", "debug/us/etc",
                             "etc/long.dat", ""})
        CHECK(!disc.added_file(none));
    // Only what the disc does not have as well
    CHECK((names_in(disc, "debug/us/stage/castle_a") == Names{"debug/us/stage/castle_a/aa.luc", "debug/us/stage/castle_a/c.luc"}));
    CHECK((names_in(disc, "debug/us/stage/my_area") == Names{"debug/us/stage/my_area/start.luc"}));
    CHECK(disc.added_in("debug/us/stage").empty() && disc.added_in("debug/us/etc").empty() && disc.added_in("").empty());
    const std::int32_t first = Outside::first_added_handle;
    for (const std::int32_t none : {0, first - 1, first + 5, -1, INT32_MIN, INT32_MAX})
        CHECK(!disc.added_file(none) && disc.added_name(none).empty());

    // The disc itself is as it was, and one read can go over its end
    const std::string image = content(game.folder.path / "disc.iso");
    std::string all(std::size_t{disc.sectors()} * sector_size, 'x');
    CHECK(disc.sectors() > end && image.size() == std::size_t{end} * sector_size);
    CHECK(disc.read(0, disc.sectors(), reinterpret_cast<std::uint8_t *>(all.data())) && all.starts_with(image));
    std::uint8_t some[3 * sector_size];
    CHECK(disc.read(end - 1, 3, some) && std::memcmp(some, &all[std::size_t{end - 1} * sector_size], sizeof some) == 0);
    CHECK(disc.read(disc.sectors() - 1, 1, some) && !disc.read(disc.sectors(), 1, some) && !disc.read(disc.sectors() - 1, 2, some));
    CHECK(!disc.read(end, 0, some) && !disc.read(~0u, 2, some));
    disc.expect(end, 1), disc.expect(disc.sectors() - 1, 5000), disc.expect(disc.sectors(), 1), disc.expect(~0u, 1);

    CHECK(game.has_told("Mod high: files in place of those of the disc: 1, new files: 1"));
    CHECK(game.has_told("Mod low: files in place of those of the disc: 1, new files: 2"));
    CHECK(game.has_told("Mod high, new: debug/us/stage/castle_a/c.luc") && game.has_told("Mod low, new: debug/us/stage/my_area/start.luc"));
}

void nothing_to_do()
{
    Game game({"debug/us/a"});
    const auto nothing = [&] {
        RegionalDisc &disc = *game.disc;
        return disc.sectors() == game.image->sectors() && !disc.added_file("debug/us/a") && disc.added_in("debug/us").empty() && game.log().empty();
    };
    CHECK(nothing());
    game.begin();
    CHECK(nothing());
    game.write("m", "files.jp/a", "for another disc");
    game.begin();
    CHECK(nothing());
}

void five_languages()
{
    std::vector<std::string> on_disc{"debug/uk/stage/a/only.luc"};
    for (const std::string language : {"uk", "fr", "de", "es", "it"})
        on_disc.push_back("debug/" + language + "/etc/ui.pck.sz");
    Game game(on_disc, mods::Disc::eu);
    game.write("m", "files/etc/ui.pck", text(5000));
    game.write("m", "files.de/etc/ui.pck", text(6000));
    game.write("m", "files/stage/a/only.luc", "in place");
    game.write("m", "files/stage/a/new.luc", "new");
    game.write("m", "files.fr/stage/a/mine.luc", "new too");
    game.begin();
    RegionalDisc &disc = *game.disc;
    const auto uk = disc.added_file("debug/uk/etc/ui.pck.sz");
    for (const std::string language : {"uk", "fr", "de", "es", "it"}) {
        const auto root = "debug/" + language + "/";
        CHECK(file(disc, root + "etc/ui.pck.sz") == packed(text(language == "de" ? 6000 : 5000)) && file(disc, root + "stage/a/new.luc") == "new");
        CHECK((disc.added_file(root + "etc/ui.pck.sz")->sector == uk->sector) == (language != "de")); // the same file lies there once
        CHECK(file(disc, root + "stage/a/only.luc").has_value() == (language == "uk"));
        CHECK(file(disc, root + "stage/a/mine.luc").has_value() == (language == "fr"));
        CHECK(names_in(disc, root + "stage/a").size() == (language == "fr" ? 2 : 1));
    }
    CHECK(game.has_told("Mod m: files in place of those of the disc: 3, new files: 2") && game.has_told("Mod m, new: debug/fr/stage/a/mine.luc"));
    CHECK(game.has_told("Mod m, new: debug/uk/stage/a/new.luc, and the same for the other languages") ||
          game.has_told("Mod m, new: debug/de/stage/a/new.luc, and the same for the other languages"));
}

void empty_files()
{
    Game game({"debug/us/a", "debug/us/b.pck.sz", "debug/us/c"});
    game.write("m", "files/a", "");
    game.write("m", "files/b.pck", "");
    game.write("m", "files/c", std::string(1, 'c'));
    game.begin();
    CHECK(file(*game.disc, "debug/us/a") == std::string(1, '\0') && file(*game.disc, "debug/us/c") == "c"); // as the disc has an empty one
    CHECK(file(*game.disc, "debug/us/b.pck.sz") == packed(""));
}

std::string stored(const std::string &from) // packed without getting smaller, in one block: right, but not for the game
{
    CHECK(from.size() < 65536);
    std::string result;
    const auto size = static_cast<std::uint32_t>(from.size());
    put(result, 0, size);
    result += '\x01';
    put(result, 5, size, 2), put(result, 7, ~size, 2);
    return result + from + "\0\0\0\0";
}

void packed_files()
{
    Game game({"debug/us/a.pck.sz", "debug/us/b.pck.sz", "debug/us/c.pck.sz", "debug/us/d.pck.sz", "debug/us/e.pck.sz"});
    const std::string own = packed(text(70'000)) + "whatever";
    game.write("m", "files/a.pck", text(100'000));
    game.write("m", "files/b.pck.sz", own);                   // stays as it is
    game.write("m", "files/c.pck.sz", stored(text(4096)));    // the game could not unpack it
    game.write("m", "files/d.pck.sz", text(3000));            // no packed file at all
    game.write("m", "files/e.pck.sz", own.substr(0, 20'000)); // only the begin of one
    game.write("m", "files/new.pck.sz", own.substr(0, 20'000));
    game.write("m", "files/tiny.pck.sz", "123");
    game.write("low", "files/e.pck", text(10));
    game.begin();
    CHECK(file(*game.disc, "debug/us/a.pck.sz") == packed(text(100'000)) && file(*game.disc, "debug/us/b.pck.sz") == own);
    CHECK(file(*game.disc, "debug/us/c.pck.sz") == packed(text(4096)));
    for (const char *none : {"debug/us/d.pck.sz", "debug/us/e.pck.sz", "debug/us/new.pck.sz", "debug/us/tiny.pck.sz"})
        CHECK(!game.disc->added_file(none) && !game.disc->added_file(none));
    for (const char *none : {"d", "e", "new", "tiny"})
        CHECK(game.has_told("Mod m: debug/us/" + std::string(none) + ".pck.sz is left out, because it is no packed file (.sz)"));
    const std::string log = game.log();
    CHECK(log.find("e.pck.sz is left out") == log.rfind("e.pck.sz is left out")); // once
    CHECK(names_in(*game.disc, "debug/us").size() == 1); // the service asks for each of these, and learns that it is not there
}

// The game has places with a fixed size for some files, and does not look whether they fit (mods/files.h)
void places_of_a_fixed_size()
{
    constexpr std::size_t of_player = 0x280000, of_head = 0x3000, of_sounds = 0x64000;
    const std::string player = "debug/us/player/g_nrm/", bank = "debug/us/sound/se/";
    const std::vector<std::string> on_disc{player + "a.pck.sz", player + "b.bin", player + "c.bin", player + "more/d.bin", bank + "one.hd", bank + "one.bd"};
    const auto rounded = [](std::size_t bytes) { return (bytes + 15) / 16 * 16; };
    // In the folder of the player: b.bin of the disc, a new file, and one that has to be packed, which can get some zeros at its end
    const std::size_t rest = of_player - rounded((player + "b.bin").size()) - 0x100000;
    std::size_t most = rest;
    while (mods::most_unpacked(most) > rest)
        most--;
    for (const bool fits : {true, false}) {
        Game game(on_disc);
        game.write("high", "files/player/g_nrm/a.pck", text(most + (fits ? 0 : 1)));
        game.write("low", "files/player/g_nrm/new.bin", text(0x100000 - 16));
        game.write("low", "files/player/g_nrm/c.bin", text(1));
        game.write("low", "files/player/g_nrm/more/d.bin", text(of_player)); // a folder of its own, for which there is a place too
        game.write("low", "files/etc/other.bin", "here");
        game.begin();
        RegionalDisc &disc = *game.disc;
        for (const char *one : {"a.pck.sz", "new.bin", "c.bin"})
            CHECK(file(disc, player + one).has_value() == fits);
        CHECK(names_in(disc, "debug/us/player/g_nrm").size() == (fits ? 1 : 0));
        CHECK(file(disc, "debug/us/etc/other.bin") == "here" && file(disc, player + "more/d.bin").has_value());
        CHECK(game.has_told("Mod high: files in place of those of the disc: 1, new files: 0") == fits);
        CHECK(game.has_told("Mod low: files in place of those of the disc: " + std::string(fits ? "2, new files: 2" : "1, new files: 1")));
        CHECK(game.has_told("The files of mods in " + player + " are left out, because with them this folder has up to 2621456 bytes unpacked "
                            "and the game has a place for 2621440") != fits);
    }
    {
        // One that says that it fills more than the whole place, and is broken: the one of the disc counts, and the others of the mod fit
        Game game(on_disc);
        std::string broken = packed(text(1000)).substr(0, 500);
        put(broken, 0, of_player + 1);
        game.write("m", "files/player/g_nrm/a.pck.sz", broken), game.write("m", "files/player/g_nrm/b.bin", text(5000));
        game.begin();
        CHECK(!game.disc->added_file(player + "a.pck.sz") && file(*game.disc, player + "b.bin") == text(5000));
        CHECK(game.has_told("Mod m: " + player + "a.pck.sz is left out, because it is no packed file (.sz)"));
        CHECK(game.has_told("Mod m: files in place of those of the disc: 1, new files: 0"));

        // As a new file it counts with what it says, because there is none on the disc that could be longer
        game.write("m", "files/player/g_nrm/new.pck.sz", broken);
        RegionalDisc again(*game.image);
        again.add_files_of_mods(game.list);
        CHECK(!again.added_file(player + "new.pck.sz") && !again.added_file(player + "b.bin"));
        CHECK(game.log().find("The files of mods in " + player + " are left out, because with them this folder has up to ") != std::string::npos);
    }
    {
        // One that can be opened, and says how large it is, but cannot be read any further. The others count, and the start waits for nobody
        Game game(on_disc);
        game.write("m", "files/player/g_nrm/a.pck.sz", packed(text(1000))), game.write("m", "files/player/g_nrm/b.bin", text(5000));
        const Away away(game.folder.path / "m/files/player/g_nrm/a.pck.sz", 4);
        const auto before = GetTickCount64();
        game.begin();
        CHECK(GetTickCount64() - before < 3000);
        CHECK(!game.disc->added_file(player + "a.pck.sz") && file(*game.disc, player + "b.bin") == text(5000));
        CHECK(game.has_told("Mod m: " + player + "a.pck.sz is left out, because it cannot be read"));
    }

    struct Bank {
        std::size_t head, sounds; // 0: the mod does not bring this half
        bool has_head, has_sounds;
    };
    for (const auto &[head, sounds, has_head, has_sounds] :
         {Bank{of_head, of_sounds, true, true}, {of_head + 1, of_sounds, false, false}, {of_head, of_sounds + 1, false, false},
          {of_head + 1, of_sounds + 1, false, false}, {of_head + 1, 0, false, false}, {of_head, 0, true, false}, {0, of_sounds, false, true},
          {0, of_sounds + 1, false, false}}) {
        Game game(on_disc);
        if (head)
            game.write("m", "files/sound/se/one.hd", text(head));
        if (sounds)
            game.write("m", "files/sound/se/one.bd", text(sounds));
        game.write("m", "files/sound/se/new.hd", text(100));
        game.begin();
        CHECK(game.disc->added_file(bank + "one.hd").has_value() == has_head && game.disc->added_file(bank + "one.bd").has_value() == has_sounds);
        CHECK(file(*game.disc, bank + "new.hd") == text(100));
        const auto told = [&](const std::string &half, const std::string &why) {
            return game.has_told("Mod m: " + bank + "one" + half + " is left out, because " + why);
        };
        CHECK(told(".hd", "it has 12289 bytes and the game has a place for 12288") == (head > of_head));
        CHECK(told(".bd", "it has 409601 bytes and the game has a place for 409600") == (sounds > of_sounds));
        CHECK(told(".hd", "it belongs to the .bd with the same name") == (head == of_head && !has_head));
        CHECK(told(".bd", "it belongs to the .hd with the same name") == (sounds == of_sounds && !has_sounds));
    }

    // One half that cannot be read, on the disc that has the banks five times
    std::vector<std::string> in_five;
    for (const std::string language : {"uk", "fr", "de", "es", "it"})
        for (const char *half : {".hd", ".bd"})
            in_five.push_back("debug/" + language + "/sound/se/one" + half);
    Game game(in_five, mods::Disc::eu);
    game.write("m", "files/sound/se/one.hd", "head"), game.write("m", "files/sound/se/one.bd", "sounds");
    game.write("m", "files.fr/sound/se/one.hd", "French");
    const HANDLE held = CreateFileW((game.folder.path / "m/files/sound/se/one.hd").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    game.begin();
    for (const std::string &path : in_five)
        CHECK(file(*game.disc, path).has_value() == path.starts_with("debug/fr/"));
    CHECK(game.has_told("Mod m: debug/de/sound/se/one.hd is left out, because it cannot be opened"));
    CHECK(game.has_told("Mod m: debug/de/sound/se/one.bd is left out, because it belongs to the .hd with the same name"));
    CHECK(game.has_told("Mod m: files in place of those of the disc: 2, new files: 0"));
    const std::string log = game.log();
    CHECK(log.find("it belongs to") == log.rfind("it belongs to")); // once for all languages
    CloseHandle(held);

    // A piece of music: a melody and its instruments
    for (const std::size_t instruments : {0x6C7E0, 0x6C7E1}) {
        Game with_music({"debug/us/sound/bgm/song.bd", "debug/us/sound/bgm/song.hd", "debug/us/sound/bgm/song.mid", "debug/us/sound/bgm/other.mid"});
        with_music.write("m", "files/sound/bgm/song.bd", text(instruments));
        for (const char *more : {"song.hd", "song.mid", "other.mid"})
            with_music.write("m", std::string("files/sound/bgm/") + more, "here");
        with_music.begin();
        const bool is_there = instruments == 0x6C7E0;
        for (const char *one : {"song.bd", "song.hd", "song.mid"})
            CHECK(with_music.disc->added_file(std::string("debug/us/sound/bgm/") + one).has_value() == is_there);
        CHECK(with_music.disc->added_file("debug/us/sound/bgm/other.mid"));
        CHECK(with_music.has_told("Mod m: debug/us/sound/bgm/song.mid is left out, because it belongs to the .bd with the same name") != is_there);
    }
}

// What the game asks for stands in the log once, with its size
void asked_for()
{
    Game game({"debug/us/a.pck.sz", "debug/us/b", "debug/us/c"});
    game.write("m", "files/a.pck", text(5000)), game.write("m", "files/b", text(300)), game.write("m", "files/c", text(300));
    game.write("m", "files/new.pck.sz", packed(text(70'000)) + "whatever");
    game.begin();
    CHECK(game.log().find("the game wants") == std::string::npos);
    for (int i = 0; i < 2; i++)
        for (const char *path : {"debug/us/a.pck.sz", "debug/us/b", "debug/us/new.pck.sz"})
            CHECK(game.disc->added_file(path));
    CHECK(!game.disc->added_file("debug/us/none"));
    CHECK(game.has_told("Mod m: the game wants debug/us/a.pck.sz, 5000 bytes unpacked") && game.has_told("Mod m: the game wants debug/us/b, 300 bytes"));
    CHECK(game.has_told("Mod m: the game wants debug/us/new.pck.sz, 70000 bytes unpacked"));
    std::string log = game.log();
    std::size_t times = 0;
    for (auto at = log.find("the game wants"); at != log.npos; at = log.find("the game wants", at + 1))
        times++;
    CHECK(times == 3);
}

// The game asks for the last ones first, and for some while they are being packed
void asked_early()
{
    std::vector<std::string> on_disc;
    for (int i = 10; i < 50; i++)
        on_disc.push_back("debug/us/" + std::to_string(i) + ".pck.sz");
    Game game(on_disc);
    std::map<std::string, std::string> expected;
    for (int i = 10; i < 50; i++) {
        const std::string bytes = text(static_cast<std::size_t>(i) * 5000);
        if (i % 3)
            game.write("m", "files/" + std::to_string(i) + ".pck", bytes);
        else
            game.write("m", "files/" + std::to_string(i) + ".pck.sz", packed(bytes));
        expected["debug/us/" + std::to_string(i) + ".pck.sz"] = packed(bytes);
    }
    for (int turn = 0; turn < 6; turn++) {
        RegionalDisc disc(*game.image);
        disc.add_files_of_mods(game.list);
        if (turn == 5)
            break; // and the end can come before all is packed
        std::vector<std::string> paths;
        for (const auto &[path, bytes] : expected)
            paths.push_back(path);
        if (turn % 2)
            std::reverse(paths.begin(), paths.end());
        else
            std::shuffle(paths.begin(), paths.end(), std::mt19937(static_cast<unsigned>(turn)));
        for (const std::string &path : paths)
            CHECK(file(disc, path) == expected[path]);
    }
}

void deleted_and_replaced()
{
    Game game({"debug/us/a", "debug/us/b"});
    game.write("m", "files/a", text(5000));
    game.write("m", "files/b", text(6000));
    game.begin();
    CHECK(std::filesystem::remove(game.folder.path / "m/files/a"));
    CHECK(MoveFileW((game.folder.path / "m/files/b").c_str(), (game.folder.path / "moved").c_str()));
    game.folder.write("m/files/b", "something else");
    CHECK(file(*game.disc, "debug/us/a") == text(5000) && file(*game.disc, "debug/us/b") == text(6000)); // until the end of the game
}

void a_drive_that_is_away()
{
    Game game({"debug/us/a", "debug/us/b", "debug/us/c.pck.sz", "debug/us/d"});
    game.write("m", "files/a", text(5000));
    game.write("m", "files/c.pck", text(9000));
    game.write("m", "files/d", text(7000));
    auto away = std::make_unique<Away>(game.folder.path / "m/files/c.pck"); // the other thread cannot read it either
    game.begin();
    std::atomic<bool> closed = false;
    game.disc->wait_until_it_is_back([&] { return closed.load(); });
    for (const auto &[path, bytes] : {std::pair<std::string, std::string>("c.pck.sz", packed(text(9000))), {"a", text(5000)}}) {
        const std::string name = path.substr(0, path.find(".sz"));
        if (!away)
            away = std::make_unique<Away>(game.folder.path / "m/files" / name);
        std::string said;
        double lasted = 0;
        std::thread other([&] {
            Sleep(1300);
            lasted = Waiting::lasts(), said = Waiting::sentence();
            away.reset();
        });
        CHECK(file(*game.disc, "debug/us/" + path) == bytes);
        other.join();
        CHECK(lasted > 1 && lasted < 10 && Waiting::lasts() == 0);
        CHECK(said.starts_with("A file of a mod cannot be read:\n") && said.ends_with(name + "\n\nThe game goes on as soon as it is there again."));
    }
    CHECK(game.log().find("A file of a mod cannot be read. The game waits until it is there again: ") != std::string::npos);
    CHECK(game.has_told("A file of a mod is there again"));

    // It has become another one while it was away
    {
        const Away gone(game.folder.path / "m/files/a");
        CHECK(MoveFileW((game.folder.path / "m/files/a").c_str(), (game.folder.path / "old").c_str()));
        game.folder.write("m/files/a", text(5000, 'b'));
        CHECK(refused([&] { file(*game.disc, "debug/us/a"); }).starts_with("A file of a mod has changed while the game was running: "));
    }
    // It stays away until the player has had enough
    const Away gone(game.folder.path / "m/files/d");
    std::thread player([&] {
        Sleep(700);
        closed = true;
    });
    CHECK(refused([&] { file(*game.disc, "debug/us/d"); }) == "the window has been closed");
    player.join();
}

void nobody_waits_for_ever() // without a player
{
    Game game({"debug/us/a"});
    game.write("m", "files/a", text(5000));
    game.begin();
    const Away away(game.folder.path / "m/files/a");
    const auto before = GetTickCount64();
    CHECK(refused([&] { file(*game.disc, "debug/us/a"); }).starts_with("A file of a mod cannot be read any more: "));
    CHECK(GetTickCount64() - before > 5000);
}

void large_file(const std::filesystem::path &file, std::int64_t size) // that takes no room on the disk
{
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD ignored;
    LARGE_INTEGER end;
    end.QuadPart = size;
    CHECK(handle != INVALID_HANDLE_VALUE && DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &ignored, nullptr));
    CHECK(SetFilePointerEx(handle, end, nullptr, FILE_BEGIN) && SetEndOfFile(handle) && CloseHandle(handle));
}

void limits()
{
    Game game({"debug/us/largest", "debug/us/more", "debug/us/a.pck.sz", "debug/us/b.pck.sz", "debug/us/c.pck.sz", "debug/us/small", "debug/us/held"});
    for (const char *name : {"small", "held"})
        game.write("m", std::string("files/") + name, "here");
    game.write("n", "files/small", "nobody gets this");
    const auto folder = game.folder.path / "m/files";
    large_file(folder / "largest", 0x7FFFFFFF), large_file(game.folder.path / "n/files/more", 0x80000000); // a mod has 4 GB at most
    large_file(folder / "a.pck", 32 << 20), large_file(folder / "b.pck", (32 << 20) + 1), large_file(folder / "c.pck.sz", (32 << 20) + 1);
    const HANDLE held = CreateFileW((folder / "held").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr); // by a program that lets nobody else in
    CHECK(held != INVALID_HANDLE_VALUE);
    game.begin();
    const auto largest = game.disc->added_file("debug/us/largest");
    constexpr std::uint32_t in_front = (mods::most_packed(32 << 20) + sector_size - 1) / sector_size; // a.pck, with the largest size that it can get
    CHECK(largest && largest->size == 0x7FFFFFFF && largest->sector == game.image->sectors() + in_front);
    std::uint8_t sector[sector_size];
    CHECK(game.disc->read(largest->sector + 0xFFFFF, 1, sector) && sector[0] == 0);
    CHECK(file(*game.disc, "debug/us/small") == "here" && game.disc->added_file("debug/us/a.pck.sz")->size < 100'000);
    for (const char *none : {"more", "b.pck.sz", "c.pck.sz", "held"})
        CHECK(!game.disc->added_file("debug/us/" + std::string(none)));
    CHECK(game.has_told("Mod n: debug/us/more is left out, because it has more than 2 GB"));
    CHECK(game.has_told("Mod m: debug/us/b.pck.sz is left out, because the game has no more than 32 MB of memory"));
    CHECK(game.has_told("Mod m: debug/us/c.pck.sz is left out, because the game has no more than 32 MB of memory"));
    CHECK(game.has_told("Mod m: debug/us/held is left out, because it cannot be opened"));
    CloseHandle(held);
}

void many_new_ones()
{
    Game game({"debug/us/a"});
    for (int i = 100; i < 160; i++)
        game.write("m", "files/new/" + std::to_string(i), std::to_string(i));
    game.begin();
    CHECK(names_in(*game.disc, "debug/us/new").size() == 60 && file(*game.disc, "debug/us/new/159") == "159");
    CHECK(game.has_told("Mod m, new: debug/us/new/149") && !game.has_told("Mod m, new: debug/us/new/150") && game.has_told("And 10 more new files of mods"));
}

// The game would find it in the list of the folder, and stop when it asks for it
void a_long_path()
{
    Game game({"debug/us/stage/castle_a/area.luc"});
    const std::string folder = "debug/us/stage/castle_a/";
    std::string apes;
    while (folder.size() + apes.size() < 249)
        apes += "\xE7\x8C\xBF";
    const std::string fits = apes + "xx.luc", one_more = apes + "xxx.luc";
    CHECK(folder.size() + fits.size() == 255);
    game.write("m", "files/stage/castle_a/area.luc", "in place");
    for (const std::string &name : {fits, one_more}) // Windows counts letters and not bytes, so it has room for both
        game.folder.write(std::filesystem::path("m/files/stage/castle_a") / std::u8string(name.begin(), name.end()), "new");
    game.begin();
    CHECK((names_in(*game.disc, "debug/us/stage/castle_a") == Names{folder + fits}));
    CHECK(game.has_told("Mod m: " + folder + one_more + " is left out, because its path in the archive has 256 bytes and the game has room for 255"));
}

void a_disc_that_nobody_knows()
{
    const auto left_out = [](const std::string &disc) {
        Game game(mods::Disc::us, disc);
        game.write("m", "files/a", "in place");
        game.begin();
        const bool is_told = game.has_told("The files of mods are left out, because the archive of this disc is not as expected");
        std::uint8_t sector[sector_size];
        CHECK(game.disc->added_file("debug/us/a").has_value() != is_told && (game.disc->sectors() == game.image->sectors()) == is_told);
        CHECK(game.disc->read(16, 1, sector) && sector[1] == 'C'); // the disc itself is there as ever
        return is_told;
    };
    const std::string good = disc_with({"debug/us/a", "debug/us/b"});
    const auto with = [&](std::size_t at, std::uint32_t value, std::size_t bytes) {
        std::string disc = good;
        put(disc, at, value, bytes);
        return disc;
    };
    constexpr std::size_t table = data_bin * sector_size;
    CHECK(!left_out(good));
    CHECK(left_out(with(20 * sector_size + 33, 'X', 1))); // it has no DATA.BIN
    for (const auto &[at, value] : {std::pair{0, 0x494657}, {8, 0}, {8, 0x7FFFFFFF}, {20, 0x7FFFFFFF}, {24, 0xFFFFFFF0}, {24, 4090}})
        CHECK(left_out(with(table + static_cast<std::size_t>(at), static_cast<std::uint32_t>(value), 4)));
    for (const auto &[at, value] : {std::pair{16, 0xFFFFu}, {18, 0xFFFF}, {32, 0}, {34, 0x1234}})
        CHECK(left_out(with(table + static_cast<std::size_t>(at), value, 2)));

    // The table is good but for a file without a size, in a folder where the sizes count
    std::string disc = disc_with({"debug/us/player/g_nrm/a"});
    put(disc, table + 32 + 8, 0);
    Game game(mods::Disc::us, disc);
    game.write("m", "files/player/g_nrm/b", "new");
    game.begin();
    CHECK(!game.disc->added_file("debug/us/player/g_nrm/b"));
    CHECK(game.has_told("The files of mods are left out, because the archive of this disc is not as expected"));
}

std::uint64_t bytes_read() // by this program so far
{
    IO_COUNTERS counters{};
    CHECK(GetProcessIoCounters(GetCurrentProcess(), &counters));
    return counters.ReadTransferCount;
}

// What the game will ask for is read by another thread before
void read_ahead()
{
    Game game({"debug/us/a", "debug/us/b", "debug/us/c.pck.sz"});
    game.write("m", "files/a", text(3'000'000));
    game.write("m", "files/b", text(10'000));
    game.write("m", "files/c.pck", text(10'000));
    game.begin();
    RegionalDisc &disc = *game.disc;
    const auto a = *disc.added_file("debug/us/a"), b = *disc.added_file("debug/us/b"), c = *disc.added_file("debug/us/c.pck.sz");
    const auto reads = [&](std::uint32_t sector, std::uint32_t count, std::uint64_t bytes) {
        const auto end = bytes_read() + bytes;
        disc.expect(sector, count);
        for (int i = 0; i < 400 && bytes_read() < end; i++)
            Sleep(5);
        Sleep(20);
        return bytes_read() == end;
    };
    CHECK(reads(a.sector + 10, 16, (16 + DiscImage::further) * std::uint64_t{sector_size}));
    CHECK(reads(b.sector, 5, 10'000) && reads(b.sector + 4, 1, 10'000 - 4 * sector_size)); // no more than the file has
    CHECK(reads(a.sector + 1000, 5000, 3'000'000 - 1000 * std::uint64_t{sector_size}));
    CHECK(reads(c.sector, 1, 0)); // it is in memory
}

// ---- the discs of the player --------------------------------------------------------------------------------------------------------------------------------

void real_discs()
{
    for (const std::string which : {"us", "eu", "jp"}) {
        if (!arguments_.contains(which))
            return;
        const Folder folder;
        open_log(folder.path / "log.txt");
        DiscImage image(argument(which));
        mods::List list;
        list.disc = which == "us" ? mods::Disc::us : which == "eu" ? mods::Disc::eu : mods::Disc::jp;
        mods::Mod &mod = list.on.emplace_back();
        mod.id = mod.name = "m", mod.folder = folder.path / "m", mod.has_files = true;
        folder.write("m/files/etc/charselect/ui.pck", text(400'000));
        folder.write("m/files/SOUND/se/gmecha.hd", text(3000)), folder.write("m/files/sound/SE/gmecha.bd", text(50'000));
        folder.write("m/files/stage/castle_a/zz_new.luc", "new"), folder.write("m/files/stage/my_area/start.luc", "new");
        folder.write("m/files/player/g_nrm/new.bin", text(90'000));
        folder.write("m/files/player/ape_mgs/new.bin", text(0x280000)); // too long
        RegionalDisc disc(image);
        disc.add_files_of_mods(list);
        const std::vector<std::string> languages = which == "eu" ? std::vector<std::string>{"uk", "fr", "de", "es", "it"} : std::vector{which};
        for (const std::string &language : languages) {
            const std::string root = "debug/" + language + "/";
            CHECK(file(disc, root + "etc/charselect/ui.pck.sz") == packed(text(400'000)) && file(disc, root + "sound/se/gmecha.bd") == text(50'000));
            CHECK(file(disc, root + "sound/se/gmecha.hd") == text(3000) && file(disc, root + "stage/my_area/start.luc") == "new");
            CHECK((names_in(disc, root + "stage/castle_a") == Names{root + "stage/castle_a/zz_new.luc"}));
            CHECK(file(disc, root + "player/g_nrm/new.bin") == text(90'000) && !disc.added_file(root + "player/ape_mgs/new.bin"));
        }
        const std::string log = content(folder.path / "log.txt");
        for (const char *line : {"Mod m: files in place of those of the disc: 3, new files: 3", "player/ape_mgs/ are left out, because with them"})
            CHECK(log.find(line) != log.npos);
        std::printf("%s passed\n", which.c_str());
    }

    // The American disc, with files of the other two, and a mod over both
    const Folder folder;
    open_log(folder.path / "log.txt");
    DiscImage image(argument("us"));
    platform::Settings settings;
    const auto name = [](const std::string &disc) {
        const auto bytes = argument(disc).u8string();
        return std::string(bytes.begin(), bytes.end());
    };
    settings.pal_disc = name("eu"), settings.jp_disc = name("jp");
    settings.jp_costumes = true, settings.voices = "uk";
    mods::List list;
    list.disc = mods::Disc::us;
    mods::Mod &mod = list.on.emplace_back();
    mod.id = mod.name = "m", mod.folder = folder.path / "m", mod.has_files = true;
    folder.write("m/files/stage/castle_b/character.pck", text(400'000)), folder.write("m/files/etc/charselect/ui.pck", text(1000));
    std::string first_ten;
    for (const std::string bank : {"boy_girl_select", "cinema", "pcvoice_boy", "pcvoice_girl", "sce_call"})
        for (const std::string half : {".bd", ".hd"}) {
            folder.write("m/files/sound/se/" + bank + half, "of the mod");
            first_ten += (first_ten.empty() ? "" : ", ") + ("debug/us/sound/se/" + bank + half);
        }
    RegionalDisc without(image, settings, {}), disc(image, settings, {});
    disc.add_files_of_mods(list);
    CHECK(file(disc, "debug/us/stage/castle_b/character.pck.sz") == packed(text(400'000)));
    CHECK(file(disc, "debug/us/etc/charselect/ui.pck.sz") == packed(text(1000)));
    CHECK(!disc.added_file("debug/us/stage/castle_b/exdb.pck.sz") && disc.sectors() > without.sectors() && without.sectors() > image.sectors());
    std::vector<std::uint8_t> one(500 * sector_size), other(one.size());
    for (std::uint32_t sector = image.find("DATA.BIN")->sector; sector + 500 <= without.sectors(); sector += sector < image.sectors() ? 100'000 : 500)
        CHECK(disc.read(sector, 500, one.data()) && without.read(sector, 500, other.data()) && one == other);
    const std::string log = content(folder.path / "log.txt");
    CHECK(log.find("Files of mods lie over these that the settings take from the second disc: " + first_ten + " and 1 more\n") != log.npos);
    std::puts("mods over regional content passed");
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"files_over_the_disc", files_over_the_disc}, {"nothing_to_do", nothing_to_do}, {"five_languages", five_languages},
                      {"empty_files", empty_files}, {"packed_files", packed_files}, {"places_of_a_fixed_size", places_of_a_fixed_size},
                      {"asked_for", asked_for}, {"asked_early", asked_early}, {"deleted_and_replaced", deleted_and_replaced},
                      {"a_drive_that_is_away", a_drive_that_is_away}, {"nobody_waits_for_ever", nobody_waits_for_ever}, {"limits", limits},
                      {"many_new_ones", many_new_ones}, {"a_long_path", a_long_path}, {"a_disc_that_nobody_knows", a_disc_that_nobody_knows},
                      {"read_ahead", read_ahead}, {"real_discs", real_discs}});
}
