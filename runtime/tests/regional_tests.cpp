// With no arguments use synthetic data. Locally, also pass US, European and Japanese retail ISOs in that order.
#include "check.h"
#include "program/regional_disc.cpp"

#include <tuple>

using namespace ae3;

namespace {

std::string refused(const std::function<void()> &action)
{
    try {
        action();
    } catch (const std::runtime_error &problem) {
        return problem.what();
    }
    return {};
}

bool has(const std::string &sentence, std::string_view words)
{
    std::printf("  %s\n", sentence.c_str());
    return sentence.find(words) != sentence.npos;
}

// The choices of an earlier start, as its log names them
void choices()
{
    platform::Settings s;
    s.pal_disc = "E:/one.iso", s.volume = 3;
    unsigned tried = 0;
    for (const std::string ratchet : {"us", "uk", "jp"})
        for (const bool costumes : {false, true})
            for (const std::string tape : {"us", "jp"})
                for (const std::string dialogue : {"us", "uk", "fr", "de", "es", "it", "jp"})
                    for (const std::string text : {"us", "uk", "fr", "de", "es", "it"})
                        for (const std::string voices : {"us", "uk", "fr", "de", "es", "it", "jp"}) {
                            platform::Settings then;
                            then.ratchet = ratchet, then.jp_costumes = costumes, then.tape30 = tape, then.dialogue = dialogue, then.monkey_text = text, then.voices = voices;
                            CHECK(choose_again(s, then.regional_selection()) && s.regional_selection() == then.regional_selection() && s.voices == voices && s.jp_costumes == costumes);
                            ++tried;
                        }
    CHECK(tried == 3 * 2 * 2 * 7 * 6 * 7 && s.pal_disc == "E:/one.iso" && s.volume == 3); // nothing else changes
    for (const std::string films : {"us", "jp"}) {
        platform::Settings then;
        then.films = films, then.title = "jp";
        CHECK(choose_again(s, then.regional_selection()) && s.regional_selection() == then.regional_selection() && s.films == films && s.title == "jp");
    }
    for (const std::string voices : {"us", "jp"}) {
        platform::Settings then;
        then.films = "jp", then.voices = voices;
        CHECK(choose_again(s, then.regional_selection()) && s.regional_selection() == then.regional_selection() && s.films == "jp" && s.voices == voices);
    }
    const auto before = s.regional_selection();
    for (const char *wrong : {"us", "us/us/us", "us/us/us/us/us/us/uk", "us/us/us/us/us/us/us/us", "xx/us/us/us", "fr/us/us/us", "us/uk/us/us",
                              "us/us/us/jp", "us/us/us/us/", "/us/us/us", "us+jp+jp/us/us/us", "us/us/us/us/us/uk", "us/us/us/us/us/"})
        CHECK(!choose_again(s, wrong) && s.regional_selection() == before);
    CHECK(choose_again(s, "") && s.regional_selection().empty());
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    Bytes plain(320, 0);
    for (auto [at, value] : {std::pair{0, 0x72312487}, {4, 3}, {8, 48}, {16, 176}, {24, 208}, {32, 272},
                             {120, 1}, {160, 1}, {164, 8}, {176, 3}, {184, 3}, {188, 24}, {224, 1}, {248, 1}})
        put(plain, at, value);
    std::memcpy(plain.data() + 88, "ape_name527", 12);
    std::memcpy(plain.data() + 128, "ape_note527", 12);
    auto packed = renamed(plain, "longer name", "a note");
    const auto result = unpack(packed);
    CHECK(text_of(result, "ape_name527") == "longer name" && text_of(result, "ape_note527") == "a note");
    packed.back() ^= 1;
    try { unpack(packed); CHECK(false); } catch (const std::runtime_error &) {}
    choices();
    if (argc == 1) return 0;

    CHECK(argc == 4);
    std::string program;
    CHECK(why_not_this_disc(argv[1], &program).empty() && program == american);
    CHECK(why_not_this_disc(argv[2], &program).empty() && program == european);
    CHECK(why_not_this_disc(argv[3], &program).empty() && program == japanese);
    DiscImage us(argv[1]), pal(argv[2]), jp(argv[3]);
    const auto container = us.find("DATA.BIN").value();
    Index original(us, container, 0xcffd75f6);
    Index uk(pal, pal.find("DATA.BIN").value(), 0x2d17b8db);
    Index japan(jp, jp.find("DATA.BIN").value(), 0x1b614a16);
    platform::Settings settings;
    settings.jp_disc = settings.pal_disc = "missing.iso";
    RegionalDisc unchanged(us, settings, {});
    CHECK(unchanged.sectors() == us.sectors());
    Bytes table(original.table.size());
    CHECK(unchanged.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()) && table == original.table);
    const auto utf8 = [](const std::filesystem::path &p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); };
    // What the player hears when the second disc is not the right one
    const auto said = [&] { return refused([&] { RegionalDisc rejected(us, settings, {}); }); };
    settings.ratchet = "uk";
    CHECK(has(said(), "The image of the European disc, from which your settings take something, cannot be used:\nmissing.iso\n\nWindows cannot find this file"));
    settings.pal_disc = utf8(argv[3]);
    CHECK(has(said(), "This is the Japanese version of Ape Escape 3.\n\nChoose another one"));
    settings.pal_disc.clear();
    CHECK(has(said(), "take something from the European disc, and the program does not know where its image is"));
    // The same for a start that goes on from an earlier one: it says nothing about settings, which can be others by now.
    const auto lost = [&]() -> std::string {
        try {
            RegionalDisc rejected(us, settings, {});
        } catch (const NoSecondDisc &problem) {
            return problem.why;
        }
        return {};
    };
    CHECK(lost() == "The program does not know where the image of the European disc is.");
    settings.pal_disc = "missing.iso";
    CHECK(has(lost(), "The image of the European disc cannot be used:\nmissing.iso\n\nWindows cannot find this file") && !has(lost(), "settings"));
    settings.ratchet = "us", settings.voices = "jp";
    CHECK(has(said(), "The image of the Japanese disc"));
    settings.voices = "us", settings.tape30 = "uk";
    CHECK(has(said(), "Tape 30 can come from the American or the Japanese disc"));
    settings.tape30 = "us", settings.films = "uk";
    CHECK(has(said(), "The films can come from the American or the Japanese disc"));
    settings.films = "us", settings.title = "uk";
    CHECK(has(said(), "The title can come from the American or the Japanese disc"));
    settings.title = "us";
    settings.ratchet = "uk";
    settings.pal_disc = utf8(argv[2]);
    settings.jp_disc = utf8(argv[3]);
    settings.jp_costumes = true;
    settings.dialogue = "fr";
    settings.voices = "uk";
    settings.tape30 = "jp";
    RegionalDisc view(us, settings, {});
    CHECK(view.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
    const auto mapped = [&](const std::string &path) {
        const auto at = original.entries.at("debug/us/" + path);
        return File{container.sector + number(table, at + 4), number(table, at + 8)};
    };
    const auto contents = [&](const std::string &path) {
        const auto f = mapped(path);
        Bytes data(blocks(f.size) * sector_size);
        CHECK(view.read(f.sector, blocks(f.size), data.data()));
        data.resize(f.size);
        return data;
    };
    CHECK(!view.read(view.sectors(), 1, table.data()));
    for (const auto *name : {"pcvoice_boy", "pcvoice_girl", "p_11_voice_b", "boy_girl_select", "boss_pink"})
        for (const auto *suffix : {".hd", ".bd"}) {
            const auto file = std::string("sound/se/") + name + suffix;
            CHECK(contents(file) == load(pal, uk.file("debug/uk/" + file)));
        }
    CHECK(mapped("movie/new_rc4.str").size == japan.file("debug/jp/movie/new_rc4.str").size);
    CHECK(contents("startup/monkeymap.xml.sz") == load(us, original.file("debug/us/startup/monkeymap.xml.sz")));
    CHECK(contents("stage/space_k/character.pck.sz") == load(pal, uk.file("debug/uk/stage/space_k/character.pck.sz")));
    CHECK(contents("stage/castle_b/exdb.pck.sz") == load(jp, japan.file("debug/jp/stage/castle_b/exdb.pck.sz")));
    for (const auto *path : {"stage/space_k/monkeytext.bin.sz", "etc/monkeybook/monkeytext.bin.sz"})
        CHECK(text_of(unpack(contents(path)), "ape_name527") == "Ape Ratchet");
    for (const auto *file : {"mpack_book.dat", "mpack_lite.dat"}) {
        const auto path = std::string("etc/monkeybook/") + file;
        const auto dst = mapped(path);
        const auto stride = number(load(us, {dst.sector, 64}), 24);
        for (unsigned id : {16, 37, 43, 307, 527}) {
            const auto start = 64 + stride * id, sector = start / sector_size, skip = start % sector_size;
            const auto count = blocks(skip + stride) + 1;
            auto &source = id == 527 ? uk : japan;
            const auto src = source.file((id == 527 ? "debug/uk/" : "debug/jp/") + path);
            auto expected = load(us, {dst.sector + sector, count * sector_size});
            auto replacement = load(source.disc, {src.sector + sector, count * sector_size});
            std::copy_n(replacement.begin() + skip, stride, expected.begin() + skip);
            Bytes actual(expected.size());
            // Two reads through the middle of a record, including the untouched bytes on either side.
            CHECK(view.read(dst.sector + sector, 1, actual.data()));
            CHECK(view.read(dst.sector + sector + 1, count - 1, actual.data() + sector_size));
            CHECK(actual == expected);
        }
    }
    for (const auto *lang : {"fr", "de", "uk", "es", "it"}) {
        settings.dialogue = settings.monkey_text = lang;
        settings.ratchet = "us";
        RegionalDisc localized(us, settings, {});
        CHECK(localized.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
        const Index spoken(pal, uk.file(std::string("debug/") + lang + "/sound/stream.bin"), sound_indices.at(lang));
        for (unsigned i = 1; i <= 8; ++i) {
            const auto line = "result_0" + std::to_string(i) + ".x";
            const auto file = mapped("sound/stream/" + line);
            Bytes heard(blocks(file.size) * sector_size);
            CHECK(localized.read(file.sector, blocks(file.size), heard.data()));
            heard.resize(file.size);
            CHECK(heard == load(pal, spoken.file("stream/" + line)));
        }
        auto book = mapped("etc/monkeybook/monkeytext.bin.sz");
        Bytes names(blocks(book.size) * sector_size);
        CHECK(localized.read(book.sector, blocks(book.size), names.data()));
        names.resize(book.size);
        CHECK(text_of(unpack(names), "ape_name527") == "SAL-3000");
    }
    const auto whole = [](auto &disc, File file) {
        Bytes to(blocks(file.size) * sector_size);
        for (unsigned at = 0, count = blocks(file.size); at < count; at += 1000)
            CHECK(disc.read(file.sector + at, std::min(1000u, count - at), to.data() + std::size_t(at) * sector_size));
        return to;
    };
    platform::Settings talk;
    talk.dialogue = "jp", talk.jp_disc = utf8(argv[3]);
    RegionalDisc spoken(us, talk, {});
    CHECK(spoken.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
    unsigned lines = 0;
    for (const auto &[path, at] : original.entries) {
        const bool changed = number(table, at + 4) != number(original.table, at + 4);
        if (!path.starts_with("debug/us/sound/stream/")) {
            CHECK(!changed);
            continue;
        }
        const auto line = path.substr(us_root.size());
        // Only the song of the title is another one on the Japanese disc and stays.
        CHECK((whole(spoken, mapped(line)) == whole(jp, japan.file("debug/jp/" + line))) == !line.ends_with("/thema30s.x"));
        lines += changed;
    }
    CHECK(lines > 1000);
    // Voice-only selections must leave streams alone and never require the other disc.
    for (const std::string lang : {"uk", "fr", "de", "es", "it", "jp"}) {
        platform::Settings only;
        only.voices = lang;
        auto &source = lang == "jp" ? japan : uk;
        (lang == "jp" ? only.jp_disc : only.pal_disc) = utf8(lang == "jp" ? argv[3] : argv[2]);
        RegionalDisc voices(us, only, {});
        CHECK(voices.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
        unsigned changed = 0;
        for (const auto &[path, at] : original.entries) {
            if (number(table, at + 4) == number(original.table, at + 4)) continue;
            const auto leaf = path.substr(us_root.size());
            CHECK(leaf == "etc/publogo/publogo.pck.sz" || (path.starts_with("debug/us/sound/se/") && (path.ends_with(".bd") || path.ends_with(".hd"))));
            auto file = mapped(leaf);
            Bytes actual(blocks(file.size) * sector_size);
            CHECK(voices.read(file.sector, blocks(file.size), actual.data()));
            actual.resize(file.size);
            CHECK(actual == load(source.disc, source.file("debug/" + lang + "/" + leaf)));
            ++changed;
        }
        CHECK(changed == 63);
    }
    // The title: the song, and of the pictures only the logo
    platform::Settings front;
    front.title = "jp", front.jp_disc = utf8(argv[3]);
    RegionalDisc title(us, front, {});
    CHECK(title.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
    unsigned moved = 0;
    for (const auto &[path, at] : original.entries)
        moved += number(table, at + 4) != number(original.table, at + 4);
    CHECK(moved == 4);
    const auto of_title = [&](const std::string &leaf) {
        const auto file = mapped(leaf);
        Bytes data(blocks(file.size) * sector_size);
        CHECK(title.read(file.sector, blocks(file.size), data.data()));
        data.resize(file.size);
        return data;
    };
    CHECK(of_title("sound/stream/thema30s.x") == load(jp, japan.file("debug/jp/sound/stream/thema30s.x")));
    for (const auto &[pictures, from, to] : {std::tuple{"etc/title/ui_title.pck.sz", 0x12750u, 0x30B90u}, {"etc/advertise/ui.pck.sz", 0x10F0u, 0x4130u}}) {
        const auto shown = unpack(of_title(pictures)), ours = unpack(load(us, original.file(std::string("debug/us/") + pictures))),
                   theirs = unpack(load(jp, japan.file(std::string("debug/jp/") + pictures)));
        CHECK(shown.size() == ours.size() && ours != theirs);
        for (std::size_t i = 0; i < shown.size(); ++i)
            if (shown[i] != (i >= from && i < to ? theirs : ours)[i])
                CHECK(false);
    }
    // The opening: the pictures belong to the title and the sound to the films.
    const std::string opening = "movie/new_advertise.str";
    const auto of_us = original.file("debug/us/" + opening), of_jp = japan.file("debug/jp/" + opening);
    for (const auto &[seen, heard] : {std::pair{"us", "jp"}, {"jp", "us"}, {"jp", "jp"}}) {
        platform::Settings both;
        both.title = seen, both.films = heard, both.jp_disc = utf8(argv[3]);
        RegionalDisc start(us, both, {});
        CHECK(start.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
        const bool japanese_pictures = both.title == "jp", japanese_voices = both.films == "jp";
        auto &disc = japanese_pictures ? jp : us, &other = japanese_voices ? jp : us;
        const auto file = japanese_pictures ? of_jp : of_us, voices = japanese_voices ? of_jp : of_us;
        auto wanted = whole(disc, file);
        const auto spoken_there = whole(other, voices);
        std::vector<Piece> from;
        for (const auto &piece : pieces_of(other, voices))
            if (piece.sound) from.push_back(piece);
        std::size_t n = 0;
        for (const auto &piece : pieces_of(disc, file))
            if (piece.sound)
                std::copy_n(spoken_there.begin() + from.at(n++).at * sector_size, piece.count * sector_size, wanted.begin() + piece.at * sector_size);
        put(wanted, 28, number(spoken_there, 28));
        CHECK(n == 350 && from.size() == n && mapped(opening).size == file.size && whole(start, mapped(opening)) == wanted);
    }
    // The films and nothing else, without the European disc
    platform::Settings only;
    only.films = "jp", only.jp_disc = utf8(argv[3]);
    RegionalDisc story(us, only, {});
    CHECK(story.read(container.sector, blocks(static_cast<unsigned>(table.size())), table.data()));
    unsigned films = 0;
    for (const auto &[path, at] : original.entries) {
        if (number(table, at + 4) == number(original.table, at + 4)) continue;
        const auto leaf = path.substr(us_root.size());
        if (leaf == "movie/new_advertise.str" || leaf == "movie/new_scene03.str" || leaf == "movie/new_scene06.str") continue; // below
        const bool demo = leaf.starts_with("movie/new_play0"); // another recording of the same stage
        CHECK(leaf.ends_with(".str") && (demo || leaf.starts_with("movie/new_scene") || leaf.starts_with("demo/s")));
        const auto file = mapped(leaf), there = japan.file("debug/jp/" + leaf), before = original.file(path);
        CHECK(file.size == there.size);
        // The subtitles have times, so both films have to have the same number of pictures.
        CHECK(demo || number(load(us, {before.sector, 64}), 8) == number(load(jp, {there.sector, 64}), 8));
        for (const auto skip : {0u, blocks(file.size) / 2, blocks(file.size) - 1}) {
            Bytes here(sector_size), expected(sector_size);
            CHECK(story.read(file.sector + skip, 1, here.data()) && jp.read(there.sector + skip, 1, expected.data()) && here == expected);
        }
        ++films;
    }
    CHECK(films == 6 + 9 + 23);
    // Films with Japanese writing: each piece of sound is the Japanese one, everything else but one number in the header is American.
    for (const auto &[name, count] : {std::pair{"movie/new_scene03.str", 538u}, {"movie/new_scene06.str", 354u}}) {
        const auto film = mapped(name), ours = original.file(std::string(us_root) + name), theirs = japan.file(std::string("debug/jp/") + name);
        CHECK(film.size == ours.size && film.sector != ours.sector);
        auto got = whole(story, film), seen = whole(us, ours);
        const auto heard = whole(jp, theirs);
        put(seen, 28, number(heard, 28));
        CHECK(std::equal(got.begin(), got.begin() + sector_size, seen.begin()));
        std::vector<Piece> sounds;
        for (const auto &piece : pieces_of(jp, theirs))
            if (piece.sound) sounds.push_back(piece);
        unsigned n = 0;
        for (const auto &piece : pieces_of(us, ours)) {
            const auto from = piece.sound ? heard.begin() + sounds.at(n++).at * sector_size : seen.begin() + piece.at * sector_size;
            CHECK(std::equal(from, from + piece.count * sector_size, got.begin() + piece.at * sector_size));
        }
        CHECK(n == sounds.size() && n == count);
    }
    std::puts("US defaults, a missing or another disc, mixed content, slot boundaries, six voice selections, the films and the title passed.");
    // A game from the European or the Japanese disc gets that disc as it is, whatever the settings say about second ones.
    for (DiscImage *const disc : {&pal, &jp}) {
        RegionalDisc single(*disc);
        CHECK(single.sectors() == disc->sectors());
        Bytes here(3 * sector_size), there(here.size());
        for (const std::uint32_t sector : {16u, disc->sectors() / 2, disc->sectors() - 3})
            CHECK(single.read(sector, 3, here.data()) && disc->read(sector, 3, there.data()) && here == there);
        CHECK(!single.read(single.sectors(), 1, here.data()));
    }
    std::puts("The European and the Japanese disc alone passed.");
}
