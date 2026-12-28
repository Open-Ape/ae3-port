// Which files of mods come into the archive of the game, and how they are packed (mods/files.h). What the archive then looks like for the game is in
// mods_disc_tests.cpp and in services/tests/test_file3.cpp.
#include "mods/files.h"
#include "mods_tests.h"
#include "picture_file.h" // renderer/

#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>

using namespace ae3::mods;

namespace {

using Texts = std::vector<std::string>;

struct Mods { // the highest one first
    Folder folder;
    List list;
    explicit Mods(std::optional<Disc> disc = {}) { list.disc = disc; }
    Mod &add(const std::string &id, const Texts &files)
    {
        Mod &mod = list.on.emplace_back();
        mod.id = mod.name = id;
        mod.folder = folder.path / id;
        std::filesystem::create_directories(mod.folder);
        for (const std::string &file : files) {
            folder.write(std::filesystem::path(id) / std::filesystem::path(std::u8string(file.begin(), file.end())), "from " + id);
            (file.starts_with("textures") ? mod.has_textures : mod.has_files) = true;
        }
        return mod;
    }
};

NamesOnDisc disc_with(const Texts &files)
{
    NamesOnDisc names;
    for (const std::string &file : files)
        names.add(file);
    return names;
}

// "+" for a new one, the path, "z" if the port packs it, the mod and where the file lies in it
Texts files_on(const Mods &mods, const NamesOnDisc &disc)
{
    Texts remarks, result;
    for (const FileOfMod &file : files_of(mods.list, disc, remarks)) {
        const Mod &mod = mods.list.on[file.mod];
        CHECK(exists(file.from));
        const auto from = file.from.lexically_relative(mod.folder).generic_u8string();
        result.push_back((file.is_new ? "+" : "") + file.path + (file.pack ? " z " : " ") + mod.id + ":" + std::string(from.begin(), from.end()));
    }
    const auto is_before = [](const std::string &a, const std::string &b) { return a.substr(a[0] == '+') < b.substr(b[0] == '+'); };
    CHECK(remarks.empty() && std::is_sorted(result.begin(), result.end(), is_before));
    return result;
}

const Texts five{"uk", "fr", "de", "es", "it"};
Texts in_all_five(const Texts &files) // "*" stands for the language
{
    Texts result;
    for (const std::string &file : files)
        for (const std::string &language : file.find('*') == file.npos ? Texts{""} : five)
            result.push_back(language.empty() ? file : file.substr(0, file.find('*')) + language + file.substr(file.find('*') + 1));
    return result;
}
Texts sorted(Texts texts)
{
    std::sort(texts.begin(), texts.end(), [](const std::string &a, const std::string &b) { return a.substr(a[0] == '+') < b.substr(b[0] == '+'); });
    return texts;
}

void places()
{
    // The table of FORMATS.md, section 6
    const Texts files{"files/sound/se/gmecha.hd", "files/etc/charselect/ui.pck", "files/stage/my_area/start.luc", "files.eu/a.bin",
                      "files.de/b.bin", "files.de/sound/se/gmecha.hd", "files.jp/c.bin", "files.us/d.bin"};
    Mods us(Disc::us), eu(Disc::eu), jp(Disc::jp);
    for (Mods *const mods : {&us, &eu, &jp})
        mods->add("m", files);
    CHECK((files_on(us, disc_with({"debug/us/sound/se/gmecha.hd", "debug/us/etc/charselect/ui.pck.sz"})) ==
           Texts{"+debug/us/d.bin m:files.us/d.bin", "debug/us/etc/charselect/ui.pck.sz z m:files/etc/charselect/ui.pck",
                 "debug/us/sound/se/gmecha.hd m:files/sound/se/gmecha.hd",
                 "+debug/us/stage/my_area/start.luc m:files/stage/my_area/start.luc"}));
    CHECK((files_on(jp, disc_with({"debug/jp/sound/se/gmecha.hd"})) ==
           Texts{"+debug/jp/c.bin m:files.jp/c.bin", "+debug/jp/etc/charselect/ui.pck.sz z m:files/etc/charselect/ui.pck",
                 "debug/jp/sound/se/gmecha.hd m:files/sound/se/gmecha.hd",
                 "+debug/jp/stage/my_area/start.luc m:files/stage/my_area/start.luc"}));
    // In every language that has it. What none has is new in all of them, and the folder for one language counts only there.
    CHECK(files_on(eu, disc_with(in_all_five({"debug/*/sound/se/gmecha.hd", "debug/uk/etc/charselect/ui.pck.sz"}))) ==
          sorted(in_all_five({"+debug/*/a.bin m:files.eu/a.bin", "+debug/de/b.bin m:files.de/b.bin",
                              "debug/uk/etc/charselect/ui.pck.sz z m:files/etc/charselect/ui.pck",
                              "debug/uk/sound/se/gmecha.hd m:files/sound/se/gmecha.hd", "debug/fr/sound/se/gmecha.hd m:files/sound/se/gmecha.hd",
                              "debug/de/sound/se/gmecha.hd m:files.de/sound/se/gmecha.hd", "debug/es/sound/se/gmecha.hd m:files/sound/se/gmecha.hd",
                              "debug/it/sound/se/gmecha.hd m:files/sound/se/gmecha.hd", "+debug/*/stage/my_area/start.luc m:files/stage/my_area/start.luc"})));
}

void names()
{
    // Capitals do not matter for what the disc has: its files, and its folders for new ones
    Mods mods(Disc::us);
    mods.add("m", {"Files/Sound/SE/Gmecha.HD", "Files/ETC/ui.PCK", "Files/STAGE/Castle_A/New.luc", "Files/STAGE/Mine/New.luc", "Files/top", "Files/desktop.ini",
                   "Files/stage/Thumbs.db", "Files/stage/.DS_Store", "readme.txt", "filesystem/x", "files.xx/x", "files.us.bak/x",
                   "Files/Stra\xC3\x9F" "e/\xE7\x8C\xBF.luc"});
    CHECK((files_on(mods, disc_with({"debug/us/sound/se/gmecha.hd", "debug/us/etc/ui.pck.sz", "debug/us/stage/castle_a/start.luc"})) ==
           Texts{"+debug/us/Stra\xC3\x9F" "e/\xE7\x8C\xBF.luc m:Files/Stra\xC3\x9F" "e/\xE7\x8C\xBF.luc", "debug/us/etc/ui.pck.sz z m:Files/ETC/ui.PCK",
                 "debug/us/sound/se/gmecha.hd m:Files/Sound/SE/Gmecha.HD", "+debug/us/stage/Mine/New.luc m:Files/STAGE/Mine/New.luc",
                 "+debug/us/stage/castle_a/New.luc m:Files/STAGE/Castle_A/New.luc", "+debug/us/top m:Files/top"}));

    // What the archive has packed is packed, also what is new and always is. The packed file itself counts more than the one that has to be packed.
    Mods packed(Disc::us);
    packed.add("m", {"files/a.pck", "files/a.pck.sz", "files/b.bin", "files/both.dat", "files/c.sz", "files/new.eff", "files/new.eft", "files/new.bin",
                     "files/new.pck", "files/new.pck.sz", "files/new.tm2", "files/new.xml", "files/x/monkeytext.bin", "files/x/monkeytext_de.bin"});
    CHECK((files_on(packed, disc_with({"debug/us/a.pck.sz", "debug/us/b.bin.sz", "debug/us/both.dat", "debug/us/both.dat.sz", "debug/us/c.sz.sz"})) ==
           Texts{"debug/us/a.pck.sz m:files/a.pck.sz", "debug/us/b.bin.sz z m:files/b.bin", "debug/us/both.dat m:files/both.dat",
                 "debug/us/c.sz.sz z m:files/c.sz", "+debug/us/new.bin m:files/new.bin", "+debug/us/new.eff.sz z m:files/new.eff",
                 "+debug/us/new.eft.sz z m:files/new.eft", "+debug/us/new.pck.sz m:files/new.pck.sz", "+debug/us/new.tm2.sz z m:files/new.tm2",
                 "+debug/us/new.xml.sz z m:files/new.xml", "+debug/us/x/monkeytext.bin.sz z m:files/x/monkeytext.bin",
                 "+debug/us/x/monkeytext_de.bin.sz z m:files/x/monkeytext_de.bin"}));

    // The folder for a language counts most, then that for the version, however the file is brought
    Mods folders(Disc::eu);
    folders.add("m", {"files/a.pck.sz", "files.eu/a.pck", "files.fr/a.pck", "files.it/a.pck.sz", "files/b", "files.eu/b", "files/only_uk", "files.de/only_uk"});
    CHECK(files_on(folders, disc_with(in_all_five({"debug/*/a.pck.sz", "debug/uk/only_uk"}))) ==
          sorted(in_all_five({"debug/uk/a.pck.sz z m:files.eu/a.pck", "debug/fr/a.pck.sz z m:files.fr/a.pck", "debug/de/a.pck.sz z m:files.eu/a.pck",
                              "debug/es/a.pck.sz z m:files.eu/a.pck", "debug/it/a.pck.sz m:files.it/a.pck.sz", "+debug/*/b m:files.eu/b",
                              "debug/uk/only_uk m:files/only_uk", "+debug/de/only_uk m:files.de/only_uk"})));

    // The same file in two folders of a mod is one file, also if it is new and has other capitals there
    Mods twice(Disc::us);
    twice.add("m", {"files/etc/New.bin", "files.us/ETC/new.BIN"});
    CHECK((files_on(twice, disc_with({"debug/us/etc/a"})) == Texts{"+debug/us/etc/new.BIN m:files.us/ETC/new.BIN"}));
}

void two_mods()
{
    Mods mods(Disc::us);
    mods.add("high", {"files/a.pck", "files/New", "files/x.hd"});
    mods.add("textures", {"textures/x.png"});
    mods.add("low", {"files.us/A.pck.sz", "files/new", "files/x.bd"});
    CHECK((files_on(mods, disc_with({"debug/us/a.pck.sz", "debug/us/x.hd", "debug/us/x.bd"})) ==
           Texts{"+debug/us/New high:files/New", "debug/us/a.pck.sz z high:files/a.pck", "+debug/us/new low:files/new", "debug/us/x.bd low:files/x.bd",
                 "debug/us/x.hd high:files/x.hd"}));

    // One whose folder is gone, or is not allowed any more, is left out, and the others stay
    std::filesystem::remove_all(mods.list.on[0].folder);
    Texts remarks;
    auto files = files_of(mods.list, disc_with({"debug/us/a.pck.sz"}), remarks);
    CHECK(files.size() == 3 && files[0].path == "debug/us/a.pck.sz" && files[0].mod == 2 && !files[0].pack);
    CHECK(remarks.size() == 1 && remarks[0].starts_with("The files of the mod high are left out: Its folder"));

    List none;
    none.disc = Disc::us;
    CHECK(files_of(none, disc_with({}), remarks).empty() && remarks.size() == 1);
}

Texts wins_in(const List &list)
{
    Texts result;
    for (const Win &win : wins_of_files(list))
        result.push_back(win.mod + " > " + win.over + ": " + win.in);
    return result;
}

void wins()
{
    Mods mods(Disc::us);
    mods.add("a", {"files/etc/ui.pck", "files.us/etc/ui.pck", "files.de/only", "files/one"});
    mods.add("b", {"files/ETC/UI.pck.sz", "files/only", "files/two"});
    mods.add("c", {"files.us/etc/ui.pck", "files.jp/one", "files/two"});
    CHECK((wins_in(mods.list) == Texts{"a > b: the file etc/ui.pck", "a > c: the file etc/ui.pck", "b > c: the file two"}));
    mods.list.disc = Disc::eu;
    CHECK((wins_in(mods.list) == Texts{"a > b: the file etc/ui.pck", "a > b: the file only", "b > c: the file two"}));
    mods.list.disc = {}; // then for any of the three
    CHECK((wins_in(mods.list) == Texts{"a > b: the file etc/ui.pck", "a > b: the file only", "a > c: the file etc/ui.pck", "a > c: the file one",
                                       "b > c: the file two"}));
    std::filesystem::remove_all(mods.list.on[0].folder);
    CHECK((wins_in(mods.list) == Texts{"b > c: the file ETC/UI.pck", "b > c: the file two"}));

    // A picture for one palette and one for all stand for the same texture, and two for different palettes do not
    const std::string sum = "6b52245b94702bf044f4124791af16a4", all = sum + "-128x64-t8", red = all + "-0000000000000001", blue = all + "-0000000000000002";
    const std::string win = ": the texture " + all;
    Mods pictures;
    pictures.add("a", {"textures/deep/in/" + red + " way out.png", "textures/no name.png", "textures/" + sum + "-64x64-t8.txt", "readme.txt"});
    pictures.add("b", {"textures/" + blue + ".PNG", "textures/" + sum + "-64x64-t8.dds"});
    pictures.add("c", {"textures/" + all + ".dds", "textures/no name.png"});
    pictures.add("d", {"textures/" + red + ".png", "textures/" + sum + "-64x64-t8.png"});
    CHECK((wins_in(pictures.list) == Texts{"a > c" + win, "b > c" + win, "a > d" + win, "b > d: the texture " + sum + "-64x64-t8"}));

    // Of more than three only two have a name, for each lower mod
    Mods packs;
    for (const auto &[id, last] : {std::pair("a", '5'), std::pair("b", '5'), std::pair("c", '3')}) {
        Texts files;
        for (char i = '1'; i <= last; i++) {
            files.push_back(std::string("files/") + i);
            files.push_back("textures/" + (i + all.substr(1)) + ".png");
        }
        packs.add(id, files);
    }
    const auto texture = [&](char i) { return "the texture " + (i + all.substr(1)); };
    CHECK((wins_in(packs.list) == Texts{"a > b: the file 1", "a > b: the file 2", "a > b: 3 more files",
                                        "a > b: " + texture('1'), "a > b: " + texture('2'), "a > b: 3 more textures",
                                        "a > c: the file 1", "a > c: the file 2", "a > c: the file 3",
                                        "a > c: " + texture('1'), "a > c: " + texture('2'), "a > c: " + texture('3')}));
}

void remarks()
{
    Mods mods;
    const auto its = [&](const std::string &id, const Texts &files) { return remarks_about_files(mods.add(id, files)); };
    CHECK(its("a", {"files/sound/se/a.hd", "files/sound/se/A.bd", "files.eu/sound/se/b.hd", "files.UK/sound/se/b.bd", "files.fr/sound/se/b.bd",
                    "files.de/sound/se/b.bd", "files.es/sound/se/b.bd", "files.it/sound/se/b.bd", "files/sound/bgm/c.mid"}).empty());
    // Each disc and each of its languages for itself, and a sentence that is not true everywhere says where it is
    const std::string end = ", so some sounds can be wrong.";
    CHECK((its("b", {"files/sound/se/a.hd", "files.de/sound/se/b.bd", "files/sound/se/d.hd", "files.us/sound/se/d.bd", "sound/se/c.bd"}) ==
           Texts{"On the European disc it has only one half of a sound bank, \"files.de/sound/se/b.bd\" without the .hd" + end,
                 "It has only one half of a sound bank, \"files/sound/se/a.hd\" without the .bd" + end,
                 "On the European and the Japanese disc it has only one half of a sound bank, \"files/sound/se/d.hd\" without the .bd" + end}));
    Texts many;
    for (int i = 0; i < 15; i++)
        many.push_back("files/" + std::to_string(i) + ".hd");
    CHECK(its("c", many).size() == 11 && remarks_about_files(mods.list.on.back()).back() == "The same with 5 more sound banks.");

    // The game has no room for more names of a stage, or for more letters
    const auto of_stage = [&](const std::string &id, int count, const std::string &name) {
        Texts files;
        for (int i = 100; i < 100 + count; i++)
            for (const char *folder : {"files/stage/castle_a/", "files.eu/stage/castle_a/", "files/sound/stream/"})
                files.push_back(folder + std::to_string(i) + name);
        return its(id, files);
    };
    const Texts too_many{"The game does not find all files in \"stage/castle_a\": no more than 64 in a folder, and fewer if their names are long."};
    CHECK(of_stage("f", 64, ".luc").empty() && of_stage("g", 65, ".luc") == too_many);
    CHECK(of_stage("h", 32, std::string(20, 'x') + ".luc").empty() && of_stage("i", 32, std::string(21, 'x') + ".luc") == too_many); // 32 times 32 bytes
    CHECK(of_stage("j", 32, std::string(17, 'x') + ".pck").empty() && of_stage("k", 32, std::string(18, 'x') + ".pck") == too_many); // with its .sz
    Texts some;
    for (int i = 100; i < 165; i++)
        some.push_back((i < 150 ? "files/stage/boss1_a/" : "files.fr/Stage/Boss1_A/") + std::to_string(i) + ".luc");
    const Texts there = its("l", some);
    CHECK(there.size() == 1 && there[0].starts_with("On the European disc the game does not find all files in \"stage/boss1_a\": no more"));

    // Most files of the European disc are there once for all languages, so the game does not look into the folder of one
    const std::string nobody_looks = " does nothing, because the game looks for it in debug/uk in every language. It belongs into files.uk.";
    const Mod &one_language =
        mods.add("n", {"files.de/stage/castle_a/monkeytext_de.bin", "files.FR/Movie/new.str", "files.es/sound/bgm/a.hd", "files.es/sound/bgm/a.bd",
                       "files.fr/etc/title/ui.pck", "files.it/stage/space_a/a.luc", "files.es/sound/bgm/p_1.mid", // these are there for each language
                       "files.uk/stage/castle_a/a.luc", "files.eu/stage/castle_a/b.luc", "files/stage/castle_a/monkeytext_de.bin"});
    CHECK((remarks_about_files(one_language, Disc::eu) ==
           Texts{"\"files.FR/Movie/new.str\"" + nobody_looks, "\"files.de/stage/castle_a/monkeytext_de.bin\"" + nobody_looks,
                 "\"files.es/sound/bgm/a.bd\"" + nobody_looks, "\"files.es/sound/bgm/a.hd\"" + nobody_looks}));
    CHECK(remarks_about_files(one_language, Disc::us).empty());
    CHECK(remarks_about_files(one_language)[0].starts_with("On the European disc \"files.FR/Movie/new.str\" does nothing"));

    // What a start leaves out, as far as that can be seen without the disc
    CHECK((its("d", {"files/debug/us/etc/a", "files/debug/us/etc/b", "files.de/etc/c"}) ==
           Texts{"Its folder files/debug does nothing. What the disc has in debug/us belongs right into the folder files."}));
    const Mod &mod = mods.add("e", {"files.jp/good.bin", "files/bad.pck.sz", "files/good.pck.sz", "files/player/g_nrm/a.pck.sz"});
    for (const auto &[file, size] : {std::pair("files/sound/se/Gmecha.hd", 0x3001u), std::pair("files/sound/se/gmecha.bd", 0x17000u),
                                     std::pair("files/etc/font/seurat_20x20.apefnt", 0x207Du), std::pair("files/large.pck", unsigned{largest_contents} + 1),
                                     std::pair("files/large.bin", unsigned{largest_contents} + 1), std::pair("files/tiny.pck.sz", 3u),
                                     std::pair("files/empty.pck", 0u)}) {
        mods.folder.write(std::filesystem::path("e") / file, "");
        resize_file(mod.folder / file, size);
    }
    for (const char *good : {"files/good.pck.sz", "files/player/g_nrm/a.pck.sz"}) {
        const Bytes packed = pack(Bytes(5'000'000, 'x'));
        mods.folder.write(std::filesystem::path("e") / good, std::string(packed.begin(), packed.end()));
    }
    CHECK((remarks_about_files(mod) ==
           Texts{"\"files/bad.pck.sz\" is left out, because it is no packed file (.sz).",
                 "On the American and the European disc \"files/etc/font/seurat_20x20.apefnt\" is left out, because it has 8317 bytes and the game has a "
                 "place for 8316.",
                 "\"files/large.pck\" is left out, because the game has no more than 32 MB of memory.",
                 "\"files/sound/se/Gmecha.hd\" is left out, because it has 12289 bytes and the game has a place for 12288.",
                 "\"files/tiny.pck.sz\" is left out, because it is no packed file (.sz)."}));

    // Of the same file in two folders of a mod the one that counts is looked at, for each disc
    const Mod &two = mods.add("m", {"files/sound/se/a.bd", "files.jp/sound/se/a.bd", "files/sound/se/a.hd", "files.us/sound/se/b.bd", "files/sound/se/b.bd",
                                    "files.eu/sound/se/b.bd", "files/sound/se/b.hd"});
    resize_file(two.folder / "files.jp/sound/se/a.bd", 0x64001); // the one in "files" would be good
    resize_file(two.folder / "files/sound/se/b.bd", 0x64001);    // and here it counts on one disc only
    CHECK((remarks_about_files(two) ==
           Texts{"On the Japanese disc \"files.jp/sound/se/a.bd\" is left out, because it has 409601 bytes and the game has a place for 409600.",
                 "On the Japanese disc \"files/sound/se/b.bd\" is left out, because it has 409601 bytes and the game has a place for 409600."}));
    // Whoever has told which disc it is hears about that one alone
    CHECK(remarks_about_files(two, Disc::us).empty() && remarks_about_files(two, Disc::eu).empty());
    CHECK((remarks_about_files(two, Disc::jp) ==
           Texts{"\"files.jp/sound/se/a.bd\" is left out, because it has 409601 bytes and the game has a place for 409600.",
                 "\"files/sound/se/b.bd\" is left out, because it has 409601 bytes and the game has a place for 409600."}));
    Mod gone;
    gone.folder = mods.folder.path / "gone";
    CHECK(remarks_about_files(gone).empty());
}

// ---- packed files --------------------------------------------------------------------------------------------------------------------------------------------

std::uint32_t head_of(const Bytes &packed)
{
    std::uint32_t size = 0;
    CHECK(packed.size() > 8);
    std::memcpy(&size, packed.data(), sizeof size);
    return size;
}

// What the game does with a packed file, step by step (func_0036CC58, C8EC, C9FC, CB04 and CB84), in a block of memory that is as large as its contents. Its
// own mistakes are checks here.
Bytes unpacked_as_in_the_game(const Bytes &packed)
{
    const auto size = static_cast<std::uint32_t>(packed.size()), room = head_of(packed);
    const auto units = [](std::uint32_t bytes) { return (bytes + 127) / 128; };
    CHECK(room > 0 && room <= most_unpacked(largest_contents));
    z_stream z{};
    CHECK(inflateInit2(&z, -15) == Z_OK);
    Bytes block;
    std::uint32_t left_at_the_end;
    if (size <= 0x40000) { // copied out, and unpacked back
        CHECK(units(size) <= units(room));
        block.resize(room);
        z.next_in = const_cast<Bytef *>(packed.data()) + 4, z.avail_in = size - 4;
        z.next_out = block.data(), z.avail_out = room;
        left_at_the_end = z.avail_in;
    } else { // moved to the end, from its last byte on
        CHECK(size <= room);
        block = packed;
        block.resize(room);
        const std::uint32_t rest = size - 4, off = room - rest;
        for (std::uint32_t i = rest; i--;)
            block[off + i] = block[4 + i];
        z.next_in = block.data() + off, z.avail_in = rest;
        z.next_out = block.data(), z.avail_out = off;
        while (true) {
            z.avail_out = room - z.total_out - z.avail_in;
            if (z.avail_in < 0x40000)
                break;
            CHECK(z.avail_out >= 4096); // otherwise it gets slow, and at 0 it does not go on
            CHECK(inflate(&z, Z_SYNC_FLUSH) == Z_OK);
        }
        left_at_the_end = z.avail_in;
    }
    CHECK(left_at_the_end <= 0x40000);
    Bytes copy(z.next_in, z.next_in + z.avail_in);
    z.next_in = copy.data(), z.avail_out = room - z.total_out;
    const int how = inflate(&z, Z_SYNC_FLUSH);
    CHECK((how == Z_OK || how == Z_STREAM_END) && z.total_out == room);
    inflateEnd(&z);
    return block;
}

// The contents come back, with nothing but zeros behind them, and no more of them than it takes
enum class Zeros { none, some };
void goes_through(const Bytes &contents, Zeros zeros)
{
    const Bytes packed = pack(contents);
    CHECK(packed.size() <= most_packed(contents.size()));
    const Bytes back = unpacked_as_in_the_game(packed);
    CHECK(zeros == Zeros::none ? back.size() == contents.size()
                               : back.size() >= std::max<std::size_t>(1, contents.size()) && back.size() <= most_unpacked(contents.size()));
    CHECK(std::equal(contents.begin(), contents.end(), back.begin()));
    CHECK(std::all_of(back.begin() + static_cast<std::ptrdiff_t>(contents.size()), back.end(), [](std::uint8_t byte) { return byte == 0; }));
    const uLong sum = adler32_z(1, back.data(), back.size());
    for (std::size_t i = 0; i < 4; i++)
        CHECK(packed[packed.size() - 1 - i] == static_cast<std::uint8_t>(sum >> (8 * i)));
    if (back.size() <= largest_contents) {
        const Unpacked read = unpack(packed);
        CHECK(read.fits && read.contents == back);
    }
}

Bytes noise(std::size_t size, std::uint32_t number = 1)
{
    std::mt19937 random(number);
    Bytes bytes(size);
    for (std::uint8_t &byte : bytes)
        byte = static_cast<std::uint8_t>(random());
    return bytes;
}
Bytes text(std::size_t size) // gets smaller by packing, but not to nothing
{
    Bytes bytes = noise(size, 7);
    for (std::uint8_t &byte : bytes)
        byte = static_cast<std::uint8_t>("abcdefghijklmnop"[byte & 15]);
    return bytes;
}
Bytes together(Bytes a, const Bytes &b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

void remarks_about_what_is_no_picture()
{
    Mods mods;
    const std::string wood = "00112233445566778899aabbccddeeff-4x2-t8", sky = std::string(32, 'e') + "-2x2-c32";
    const auto png = [](std::uint32_t width, std::uint32_t height) {
        const std::vector<std::uint8_t> file = renderer::packed_png(width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4, 200));
        return std::string(file.begin(), file.end());
    };
    const auto its = [&](const std::string &id, const std::vector<std::pair<std::string, std::string>> &files) {
        const Mod &mod = mods.add(id, {});
        for (const auto &[path, contents] : files)
            mods.folder.write(std::filesystem::path(id) / std::filesystem::path(std::u8string(path.begin(), path.end())), contents);
        return remarks_about_pictures(mod);
    };
    CHECK(its("good", {{"textures/" + wood + ".png", png(4, 2)}, {"Textures/hub/" + wood + "-0123456789abcdef a door.PNG", png(64, 32)},
                       {"textures/how it was painted.txt", "in small steps"}, {"textures/wood.psd", "layers"}, {"textures/Thumbs.db", "of Windows"},
                       {"files/etc/photo.jpg", "a file of the game can have each name"}, {"read me.png", "not in textures"}})
              .empty());
    CHECK((its("bad", {{"textures/a/" + wood + ".png", png(4, 2)}, {"textures/b/" + wood + " again.png", png(4, 2)}, {"textures/" + sky + ".png", png(3, 2)},
                       {"textures/" + sky + "x.png", png(2, 2)}, {"textures/hübsch.dds", "DDS "}, {"textures/" + sky + ".jpg", "a photo"},
                       {"textures/c/" + std::string(32, 'a') + "-8x8-t4.png", "\xFF\xD8\xFF\xE0 is how a JPG file begins"},
                       {"textures/c/" + std::string(32, 'b') + "-8x8-t4.dds", ""}, {"textures/c/" + std::string(32, 'c') + "-1x1-t4.png", png(17, 17)}}) ==
           Texts{"\"textures/b/" + wood + " again.png\" has the same name as \"textures/a/" + wood + ".png\", and that one counts.",
                 "\"textures/c/" + std::string(32, 'a') + "-8x8-t4.png\" is neither a PNG file nor a DDS file.",
                 "\"textures/c/" + std::string(32, 'b') + "-8x8-t4.dds\" is damaged: its end is missing.",
                 "\"textures/c/" + std::string(32, 'c') + "-1x1-t4.png\" is 17 times as large as its texture, and 16 times is the most.",
                 "\"textures/" + sky + ".jpg\" does nothing, because it is neither a PNG file nor a DDS file.",
                 "\"textures/" + sky + ".png\" is not a whole number of times as large as its texture: 3x2 for 2x2.",
                 "\"textures/" + sky + "x.png\" has not the name of a texture, so nobody can know which one it is for.",
                 "\"textures/hübsch.dds\" has not the name of a texture, so nobody can know which one it is for."}));
    std::vector<std::pair<std::string, std::string>> many;
    for (int i = 0; i < 12; i++)
        many.emplace_back("textures/" + std::to_string(i) + ".png", png(1, 1));
    const Texts of_many = its("many", many);
    CHECK(of_many.size() == 11 && of_many.back() == "The same with 2 more pictures.");
    Mod &gone = mods.add("gone", {});
    gone.folder = mods.folder.path / "nowhere";
    CHECK(remarks_about_pictures(gone).empty());
}

// The files for which the game has a place with a fixed size, on all three discs
void fixed_places()
{
    const struct {
        const char *path;
        std::uint32_t size;
        bool is_for_folder = false;
    } expected[] = {
        {"debug/us/player/g_nrm/", 0x280000, true}, {"debug/fr/player/b_nrm/a.pck.sz", 0x280000, true}, {"debug/jp/player/ape_mgs/new", 0x280000, true},
        {"debug/uk/player/g_mgc/a.pck.sz", 0x140000, true}, {"debug/us/player/b_new/a.pck.sz", 0x140000, true},
        {"debug/us/player/gm_sup/a.pck.sz", 0x19000, true}, {"debug/us/player/g_nrm_mini/a.pck.sz", 0}, {"debug/us/player/b_nrm_mini/", 0},
        {"debug/us/players/a", 0},
        {"debug/us/etc/font/seurat_20x20.apefnt", 0x207C}, {"debug/fr/etc/font/seurat_20x20_1ff.apefnt", 0x207C},
        {"debug/uk/etc/font/seurat_20x20_1ff.ttxbin", 0x1C04}, {"debug/es/etc/font/limited_jis.apefnt", 0xE48}, {"debug/us/etc/font/new.apefnt", 0},
        {"debug/jp/etc/font/girl_seurat_18x18.apefnt", 0x4B000},
        {"debug/us/sound/se/stationed.hd", 0}, {"debug/us/sound/se/stationed.bd", 0x70000}, {"debug/de/sound/se/gmecha.hd", 0x3000},
        {"debug/jp/sound/se/gmecha.bd", 0x171D0}, {"debug/us/sound/se/saruvoice.bd", 0x7800}, {"debug/us/sound/se/pcvoice_boy.bd", 0x2A800},
        {"debug/us/sound/se/p_mgc.bd", 0xC800}, {"debug/us/sound/se/seaside.bd", 0x64000}, {"debug/us/sound/se/new.bd", 0x64000},
        {"debug/us/sound/se/bay.bd", 270'000}, {"debug/fr/sound/se/bay_a.bd", 139'600}, {"debug/us/sound/se/bay.hd", 0x3000},
        {"debug/us/sound/se/ciscocity.bd", 350'000}, {"debug/us/sound/se/ciscocity_c.bd", 59'600}, {"debug/jp/sound/se/toyhouse.bd", 170'000},
        {"debug/jp/sound/se/toyhouse_g.bd", 239'600}, {"debug/us/sound/se/space.bd", 50'000}, {"debug/uk/sound/se/space_c.bd", 359'600},
        {"debug/us/sound/se/new.txt", 0}, {"debug/uk/sound/bgm/s_22.bd", 0x6C7E0}, {"debug/us/sound/bgm/p_2.bd", 0x32000},
        {"debug/us/sound/bgm/s_22.hd", 0}, {"debug/us/sound/bgm/s_22.mid", 0},
        {"debug/us/etc/title/ui_title.pck.sz", 0}, {"debug/us/", 0}, {"debug", 0}, {"", 0},
    };
    for (const auto &[path, size, is_for_folder] : expected)
        CHECK(place_for(path).size == size && place_for(path).is_for_folder == is_for_folder);
}

// The game has room for so many bytes of a path. In "files" a mod can have longer ones, with letters that take two or three bytes
void long_paths()
{
    const std::string ape = "\xE7\x8C\xBF", path = "debug/us/stage/castle_a/";
    std::string name = ".luc";
    while (path.size() + ape.size() + name.size() <= 255)
        name = ape + name;
    while (path.size() + name.size() < 255)
        name = "x" + name;
    CHECK(why_it_is_left_out(path + name, 1, 1).empty());
    CHECK(why_it_is_left_out(path + "x" + name, 1, 1) == "its path in the archive has 256 bytes and the game has room for 255");
    Mods mods;
    CHECK(remarks_about_files(mods.add("good", {"files/stage/castle_a/" + name})).empty());
    const Texts said = remarks_about_files(mods.add("bad", {"files/stage/castle_a/x" + name}));
    CHECK(said.size() == 1 && said[0].ends_with(" is left out, because its path in the archive has 256 bytes and the game has room for 255."));
}

void packing()
{
    using enum Zeros;
    for (const std::size_t size : {0, 1, 15, 16, 100, 119, 120, 121, 127, 128, 129, 4095, 4096, 65535, 65536}) {
        goes_through(noise(size), some);
        goes_through(text(size), size < 200 ? some : none);
        goes_through(Bytes(size, 0), size ? none : some);
    }
    // Around the size from which on the game unpacks in another way
    for (int more = -5000; more <= 400; more += more < -400 ? 919 : 50)
        goes_through(noise(static_cast<std::size_t>(0x40000 + more)), some);
    for (const std::size_t size : {600'000, 3'000'000}) {
        goes_through(noise(size), some);
        goes_through(text(size), none);
        goes_through(together(noise(size), Bytes(size, 0)), none); // the room at the begin is enough for all of it
        goes_through(together(Bytes(size, 0), noise(size)), some); // it is large at the begin, and gone when the noise comes
        goes_through(together(noise(size), text(size / 100)), some);
        goes_through(together(noise(size), Bytes(3000, 0)), some); // almost enough
    }
}

void the_largest()
{
    goes_through(noise(largest_contents), Zeros::some);
}

void broken_packed_files()
{
    const auto is_broken = [](const Bytes &packed) { return unpack(packed).contents.empty(); };
    const Bytes contents = text(50'000), good = pack(contents);
    CHECK(unpack(good).contents == contents && unpack(good).fits);
    for (std::size_t size = 0; size < 12; size++)
        CHECK(is_broken(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size))) && is_broken(Bytes(size, 0)) && is_broken(Bytes(size, 0xFF)));
    const auto with = [&](std::size_t at, std::uint8_t byte) {
        Bytes other = good;
        other[at] = byte;
        return other;
    };
    CHECK(is_broken(with(0, good[0] + 1)) && is_broken(with(0, good[0] - 1)) && is_broken(with(3, 1)) && is_broken(with(3, 0xFF))); // another size than it has
    CHECK(is_broken(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(good.size() / 2))));
    CHECK(unpack(with(good.size() - 1, good.back() + 1)).fits); // nobody looks at the sum, neither does the game
    for (std::uint32_t i = 0; i < 300; i++) { // whatever it says, nothing happens outside of it
        Bytes nonsense = noise(i % 100 + 1, i);
        if (nonsense.size() > 4)
            nonsense[2] &= 7, nonsense[3] = 0;
        (void)unpack(nonsense);
        const Unpacked changed = unpack(with(4 + i * 7, static_cast<std::uint8_t>(i)));
        CHECK(changed.contents.empty() || changed.contents.size() == contents.size());
    }

    // Packed by somebody else: right, but nothing that the game could unpack where it lies
    const auto stored = [](const Bytes &from) {
        Bytes packed(from.size() + from.size() / 1000 + 100);
        z_stream z{};
        CHECK(deflateInit2(&z, 0, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        const auto size = static_cast<std::uint32_t>(from.size());
        std::memcpy(packed.data(), &size, 4);
        z.next_in = const_cast<Bytef *>(from.data()), z.avail_in = size;
        z.next_out = packed.data() + 4, z.avail_out = static_cast<uInt>(packed.size() - 8);
        CHECK(deflate(&z, Z_FINISH) == Z_STREAM_END);
        packed.resize(8 + z.total_out);
        deflateEnd(&z);
        return packed;
    };
    for (const std::size_t size : {128, 5000, 600'000}) {
        const Bytes from = size % 128 ? text(size - size % 128) : text(size);
        const Unpacked read = unpack(stored(from));
        CHECK(read.contents == from && !read.fits);
        CHECK(unpacked_as_in_the_game(pack(read.contents)) == from);
    }
}

} // namespace

int main(int count, char **words)
{
    return run_cases(count, words,
                     {{"places", places}, {"names", names}, {"two_mods", two_mods}, {"wins", wins}, {"remarks", remarks}, {"pictures", remarks_about_what_is_no_picture}, {"fixed_places", fixed_places},
                      {"long_paths", long_paths}, {"packing", packing}, {"the_largest", the_largest}, {"broken_packed_files", broken_packed_files}});
}
