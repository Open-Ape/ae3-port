// Tests of the memory cards that need nothing of the game's: names, the folder, saves that are cut off, answers and
// time.
#include "board.h"
#include "cards.h"
#include "check.h"
#include "oddities.h" // common/

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

namespace fs = std::filesystem;
using services::Bytes;
using services::CardFolder;
using services::Cards;

class World final : public ae3::Outside {
public:
    std::string cards[2];
    int second = 12;
    std::vector<std::string> notes;
    int waits = 0;
    void waits_for_files(bool begins) override {
        waits += begins ? 1 : -1;
        CHECK(waits == int(begins)); // each time comes to its end, and none is inside another
    }
    void note(const std::string& line) override { notes.push_back(line); }
    std::uint32_t disc_sectors() override { return 0; }
    bool read_disc(std::uint32_t, std::uint32_t, std::uint8_t*) override { return false; }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2005, 11, 25, 23, 34, second}; }
    std::string card_folder(unsigned slot) override {
        if (refuses) throw std::runtime_error("something that nobody has thought of");
        return cards[slot];
    }
    bool refuses = false;
    bool is_same_card(const std::string& before, const std::string& now) override {
        return !moved_from.empty() && before == moved_from && now == cards[0];
    }
    void card_written(unsigned) override { ++written; }
    std::string moved_from;
    int written = 0;
    bool read_main(std::uint32_t address, std::span<std::uint8_t> to) override {
        if (address + to.size() > main.size()) return false;
        std::copy_n(main.begin() + address, to.size(), to.begin());
        return true;
    }
    Bytes main = Bytes(0x20000);
};

// A folder of its own for each test.
struct Folder {
    fs::path path;
    Folder() {
        static std::random_device random;
        path = fs::temp_directory_path() / ("test_cards_" + std::to_string(random()) + '_' + std::to_string(random()));
        fs::create_directories(path);
    }
    ~Folder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    void write(const std::string& name, const std::string& text) const {
        fs::create_directories((path / name).parent_path());
        std::ofstream(path / name, std::ios::binary) << text;
    }
    [[nodiscard]] std::string read(const std::string& name) const {
        std::ifstream file(path / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    [[nodiscard]] int files() const {
        int count = 0;
        for (const auto& entry : fs::recursive_directory_iterator(path)) count += entry.is_regular_file();
        return count;
    }
};

using Kind = services::ClockBoard::Event::Kind;

class Console {
public:
    explicit Console(services::Timing timing = {}) : board(world, timing), cards(board), main(world.main) {}
    explicit Console(const Folder& folder) : Console() {
        world.cards[0] = folder.path.string();
        (void)info();
    }

    std::int32_t call(std::uint32_t function, const Bytes& sent) {
        cards.call(Cards::server, function, sent, 12, ++number);
        while (board.next_event() != ~std::uint64_t{0}) board.run_to(board.next_event());
        events = board.take_events();
        CHECK(!events.empty() && events.back().kind == Kind::answer && events.back().number == number);
        for (const auto& event : events)
            if (event.kind == Kind::copy) std::copy(event.data.begin(), event.data.end(), main.begin() + event.address);
        return services::get<std::int32_t>(events.back().data, 0);
    }
    std::int32_t by_handle(std::uint32_t function, std::vector<std::uint32_t> fields, const std::string& with = {}) {
        Bytes sent(48);
        if (!fields.empty()) std::memcpy(sent.data(), fields.data(), fields.size() * 4);
        std::copy(with.begin(), with.end(), sent.begin() + 32);
        return call(function, sent);
    }
    std::int32_t by_name(std::uint32_t function, const std::string& name, std::uint32_t flags = 0,
            std::uint32_t most = 0, std::uint32_t table = 0) {
        Bytes sent(1044);
        const std::uint32_t head[5] = {0, 0, flags, most, table};
        std::memcpy(sent.data(), head, sizeof head);
        std::copy(name.begin(), name.end(), sent.begin() + 20);
        return call(function, sent);
    }
    std::int32_t info() { return by_handle(1, {0, 0, 0, 1, 1, 1, 0, 0x1000}); }
    // The game asks in every picture as long as one of its menus for the card is open. This is the first time in a while.
    std::int32_t opens_a_menu() {
        board.run_to(board.now() + 2 * services::second);
        return info();
    }
    std::uint32_t free_clusters() {
        CHECK(info() == 0);
        return services::word(main, 0x1004);
    }
    std::int32_t format() { return by_handle(0x10, {0, 0, 0}); }
    std::int32_t open(const std::string& name, std::uint32_t flags) { return by_name(2, name, flags); }
    std::int32_t close(std::int32_t file) { return by_handle(3, {static_cast<std::uint32_t>(file)}); }
    std::int32_t write(std::int32_t file, const std::string& text) {
        const auto size = static_cast<std::uint32_t>(text.size());
        if (size <= 16) return by_handle(6, {static_cast<std::uint32_t>(file), 0, 0, 0, 0, size, 0, 0}, text);
        std::copy(text.begin(), text.end(), main.begin() + 0x10000);
        return by_handle(6, {static_cast<std::uint32_t>(file), 0, 0, size, 0, 0, 0x10000, 0});
    }
    // Reads as the library does: the two ends are put in place from their own block.
    std::string read(std::int32_t file, std::uint32_t size, std::uint32_t to = 0x8000) {
        const std::int32_t got = by_handle(5, {static_cast<std::uint32_t>(file), 0, 0, size, 0, 0, to, 0x2000});
        CHECK(got >= 0);
        for (std::uint32_t end = 0; end < 2; ++end)
            std::copy_n(main.begin() + 0x2010 + end * 64, services::word(main, 0x2000 + end * 4),
                    main.begin() + services::word(main, 0x2008 + end * 4));
        return {main.begin() + to, main.begin() + to + got};
    }
    std::vector<std::string> list(const std::string& pattern) {
        const std::int32_t count = by_name(13, pattern, 0, 100, 0x4000);
        CHECK(count >= 0);
        std::vector<std::string> names;
        for (std::int32_t i = 0; i < count; ++i)
            names.push_back(services::text(main, 0x4020 + static_cast<std::size_t>(i) * 64, 32));
        return names;
    }
    void save(const std::string& name, const std::string& text) {
        const std::int32_t file = open(name, 0x202);
        CHECK(file >= 0);
        CHECK(write(file, text) == static_cast<std::int32_t>(text.size()));
        CHECK(close(file) == 0);
    }
    std::string load(const std::string& name) {
        const std::int32_t file = open(name, 1);
        CHECK(file >= 0);
        const std::string text = read(file, 0x4000);
        CHECK(close(file) == 0);
        return text;
    }

    World world;
    services::ClockBoard board;
    Cards cards;
    Bytes& main; // the program's, the services fetch from it
    std::uint32_t number = 0;
    std::vector<services::ClockBoard::Event> events;
};

std::string long_text(std::size_t size, unsigned seed = 1) {
    std::mt19937 random(seed);
    std::string text(size, ' ');
    for (char& c : text) c = static_cast<char>(random());
    return text;
}

void names() {
    const auto both = [](const std::string& name, const std::string& host) {
        CHECK(CardFolder::host_name(name) == host);
        CHECK(CardFolder::card_name(host) == name);
    };
    both("BISCPS-15096-G00", "BISCPS-15096-G00");
    both("icon.sys", "icon.sys");
    both("..", "%2E%2E");
    both(".", "%2E");
    both(".hidden", "%2Ehidden");
    both("end.", "end%2E");
    both("end ", "end%20");
    both("a\\b:c*?\"<>|", "a%5Cb%3Ac%2A%3F%22%3C%3E%7C");
    both("a/b", "a%2Fb");
    both("100%", "100%25");
    both("CON", "%43ON");
    both("nul.txt", "%6Eul.txt");
    both("Com1", "%43om1");
    both("COMET", "COMET");
    both("\x83\x5C", "%83%5C");
    both("x.new~", "x.new%7E");
    both("_card_index.txt", "%5Fcard_index.txt");
    both("_pcsx2_index", "%5Fpcsx2_index");
    both("", "%");
    CHECK(CardFolder::card_name("save%=2") == "save");
    std::mt19937 random(3);
    for (int i = 0; i < 20000; ++i) {
        std::string name(random() % 32, ' ');
        for (char& c : name) c = static_cast<char>(1 + random() % 255);
        const std::string host = CardFolder::host_name(name);
        CHECK(CardFolder::card_name(host) == name);
        CHECK(host.find_first_of("/\\:*?\"<>|~") == std::string::npos && host != "." && host != ".." && !host.empty());
        for (const char c : host) CHECK(c >= ' ' && c < 0x7F);
    }
}

void no_card() {
    Console console;
    CHECK(console.info() == -11);
    CHECK(console.open("/A", 1) == -12);
    CHECK(console.format() == -12);
    CHECK(console.by_handle(0xFE, {}) == 0);
    CHECK(services::word(console.events.back().data, 4) >= 0x20A && services::word(console.events.back().data,
            8) >= 0x20E);
}

void new_card() {
    const Folder folder;
    Console console;
    console.world.cards[0] = folder.path.string();
    CHECK(console.open("/A", 1) == -12); // nobody has looked at it yet
    CHECK(console.info() == -2);
    CHECK(console.info() == 0 && services::word(console.main, 0x1000) == 2 &&
            services::word(console.main, 0x1000 + 144) == 0);
    CHECK(console.open("/A", 1) == -2);
    CHECK(console.format() == 0);
    CHECK(console.free_clusters() == 8000);
    CHECK(services::word(console.main, 0x1000 + 144) == 1);
    console.world.cards[0].clear();
    CHECK(console.info() == -11);
    console.world.cards[0] = folder.path.string();
    CHECK(console.info() == -1);
    CHECK(console.info() == 0);
}

void saves_are_plain_files() {
    const Folder folder;
    const std::string save = long_text(10240), icon = long_text(964, 2);
    {
        Console console(folder);
        CHECK(console.format() == 0);
        CHECK(console.open("/GAME", 0x40) == 0);
        console.save("/GAME/GAME00", save);
        console.save("/GAME/icon.sys", icon);
        CHECK(console.free_clusters() == 8000 - 1 - 1 - 1 - 10 - 1); // the root grows, GAME, GAME grows, the files
        CHECK((console.list("/GAME/*") == std::vector<std::string>{".", "..", "GAME00", "icon.sys"}));
    }
    CHECK(folder.read("GAME/GAME00") == save);
    CHECK(folder.read("GAME/icon.sys") == icon);
    CHECK(folder.files() == 3); // and the index
    Console console(folder);
    CHECK(console.load("/GAME/GAME00") == save);
    CHECK(console.load("/GAME/icon.sys") == icon);
    CHECK(console.free_clusters() == 7986);
    CHECK(console.by_name(15, "/GAME") == -6);
    CHECK(console.by_name(15, "/GAME/GAME00") == 0 && console.by_name(15, "/GAME/icon.sys") == 0 &&
            console.by_name(15, "/GAME") == 0);
    CHECK(folder.files() == 1 && !fs::exists(folder.path / "GAME"));
}

void old_save_stays_until_close() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    console.save("/SAVE", "the old one");
    const std::int32_t file = console.open("/SAVE", 0x202);
    CHECK(console.write(file, "half of the ") == 12);
    CHECK(folder.read("SAVE") == "the old one");
    CHECK(console.open("/OTHER", 0x40) == 0); // something else reaches the folder meanwhile
    CHECK(folder.read("SAVE") == "the old one");
    { // the power goes, and somebody looks at the folder again
        Console later(folder);
        CHECK(later.load("/SAVE") == "the old one");
    }
    CHECK(console.write(file, "new one") == 7);
    CHECK(console.by_handle(10, {static_cast<std::uint32_t>(file)}) == 0);
    CHECK(folder.read("SAVE") == "half of the new one");
    CHECK(console.write(file, " and more") == 9);
    CHECK(folder.read("SAVE") == "half of the new one");
    CHECK(console.close(file) == 0);
    CHECK(folder.read("SAVE") == "half of the new one and more");
}

void cut_off_saves_are_cleared_away() {
    const Folder folder;
    {
        Console console(folder);
        CHECK(console.format() == 0 && console.open("/D", 0x40) == 0);
        console.save("/D/SAVE", "good");
    }
    folder.write("D/SAVE.new~", "ha");
    folder.write("_card_index.txt.new~", "memory");
    Console console(folder);
    CHECK(console.load("/D/SAVE") == "good");
    CHECK(!fs::exists(folder.path / "D/SAVE.new~") && !fs::exists(folder.path / "_card_index.txt.new~"));
}

// Between two steps of save() the index may be older than the files.
void folder_without_or_with_an_old_index() {
    const Folder folder;
    {
        Console console(folder);
        CHECK(console.format() == 0 && console.open("/D", 0x40) == 0);
        console.save("/D/GONE", "x");
        console.save("/D/LONGER", "short");
    }
    fs::remove(folder.path / "D/GONE");
    folder.write("D/LONGER", "not so short any more");
    folder.write("D/NEW", "new");
    folder.write("_pcsx2_superblock", "not a save");
    {
        Console console(folder);
        // in the place of the one that is gone
        CHECK((console.list("/D/*") == std::vector<std::string>{".", "..", "NEW", "LONGER"}));
        CHECK(console.load("/D/LONGER") == "not so short any more" && console.load("/D/NEW") == "new");
        CHECK(console.list("/*") == std::vector<std::string>{"D"});
    }
    fs::remove(folder.path / "_card_index.txt");
    folder.write("_card_index.txt", "nonsense\n\n\n1 2 3");
    Console console(folder);
    CHECK((console.list("/D/*") == std::vector<std::string>{".", "..", "LONGER", "NEW"}));
    CHECK(folder.read("_pcsx2_superblock") == "not a save");
    CHECK(console.format() == 0);
    CHECK(folder.read("_pcsx2_superblock") == "not a save"); // formatting removes only what is on the card
    CHECK(!fs::exists(folder.path / "D"));
}

void attributes_survive() {
    const Folder folder;
    Bytes information(64);
    for (std::size_t i = 0; i < 8; ++i) information[i] = information[i + 8] = static_cast<std::uint8_t>(i + 1);
    information[24] = 0x77;
    std::memcpy(&information[32], "NEW NAME", 8);
    {
        Console console(folder);
        CHECK(console.format() == 0);
        CHECK(console.open("/D", 0x40) == 0);
        console.save("/D/A", "content");
        console.save("/D/B", "content of b");
        CHECK(console.by_name(15, "/D/A") == 0);
        std::copy(information.begin(), information.end(), console.main.begin() + 0x3000);
        CHECK(console.by_name(14, "/D/B", 0x1B, 0, 0x3000) == 0);
        CHECK(console.by_name(14, "/D/B", 0x1B, 0, 0x3000) == -4);
        CHECK(console.by_name(18, "/D") == 1);
        std::memcpy(&console.main[0x3020], "MOVED\0", 6);
        CHECK(console.by_name(14, "/D", 0x10, 0, 0x3000) == 0);
    }
    CHECK(folder.read("MOVED/NEW NAME") == "content of b" && !fs::exists(folder.path / "D"));
    Console console(folder);
    CHECK(console.by_name(18, "/MOVED") == 1);
    CHECK((console.list("/MOVED/N*") == std::vector<std::string>{"NEW NAME"}));
    CHECK(std::equal(information.begin(), information.begin() + 16, console.main.begin() + 0x4000));
    CHECK(services::word(console.main, 0x4000 + 24) == 0x77);
}

void names_that_look_the_same() {
    const Folder folder;
    const std::map<std::string, std::string> files{{"save", "1"}, {"SAVE", "2"}, {"Save", "3"}, {"..\\..\\x", "4"},
            {"CON", "5"}};
    {
        Console console(folder);
        CHECK(console.format() == 0);
        for (const auto& [name, text] : files) console.save("/" + name, text);
    }
    CHECK(folder.files() == 6);
    Console console(folder);
    for (const auto& [name, text] : files) CHECK(console.load("/" + name) == text);
    CHECK(console.list("/*").size() == files.size());
}

void ends_of_a_read() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    const std::string text = long_text(9000);
    console.save("/A", text);
    const std::int32_t file = console.open("/A", 1);
    std::mt19937 random(5);
    for (int i = 0; i < 300; ++i) {
        const std::uint32_t at = random() % 9200, size = random() % 9000, to = 0x8000 + random() % 200;
        CHECK(console.by_handle(4, {static_cast<std::uint32_t>(file), 0, 0, 0, at,
                0}) == static_cast<std::int32_t>(at));
        CHECK(console.read(file, size, to) == (at < text.size() ? text.substr(at, size) : ""));
        for (std::size_t k = 0; k + 2 < console.events.size(); ++k) {
            CHECK(console.events[k].address % 64 == 0 && console.events[k].data.size() % 64 == 0);
        }
        CHECK(console.events[console.events.size() - 2].address == 0x2000); // the ends, then the answer
    }
}

void one_after_the_other() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    console.save("/A", long_text(5120));
    const std::int32_t file = console.open("/A", 1);
    const std::uint64_t begin = console.board.now();
    Bytes sent(48);
    const std::uint32_t fields[8] = {static_cast<std::uint32_t>(file), 0, 0, 5120, 0, 0, 0x8000, 0x2000};
    std::memcpy(sent.data(), fields, sizeof fields);
    console.cards.call(Cards::server, 5, sent, 4, 1001);
    const Bytes again(48);
    console.cards.call(Cards::server, 4, again, 4, 1002); // back to the beginning, asked for before the read is done
    CHECK(console.board.take_events().empty());
    const std::uint64_t reading = console.board.timing().card(5120), seeking = console.board.timing().card(0);
    console.board.run_to(begin + reading - 1);
    CHECK(console.board.take_events().empty());
    console.board.run_to(begin + reading);
    auto events = console.board.take_events();
    CHECK(events.size() == 3 && events.back().number == 1001 && events.back().data.size() == 4);
    CHECK(services::word(events.back().data, 0) == 5120);
    console.board.run_to(begin + reading + seeking);
    events = console.board.take_events();
    CHECK(events.size() == 1 && events[0].number == 1002 && services::word(events[0].data, 0) == 0);
}

void stops_with_a_message() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    const auto stops = [](const auto& what, const std::string& word) {
        try {
            what();
        } catch (const std::exception& e) {
            return std::string(e.what()).find(word) != std::string::npos;
        }
        return false;
    };
    for (const std::uint32_t function : {0u, 19u, 53u, 0x70u, 0x33u})
        CHECK(stops([&] { (void)Console().by_handle(function, {}); }, "has no function"));
    CHECK(stops([&] { (void)Console(folder).by_name(15, "/A", 1); }, "deleted file"));
    World world;
    world.main.clear();
    world.cards[0] = folder.path.string();
    services::ClockBoard board(world);
    Cards cards(board);
    Bytes sent(48);
    sent[4 * 3] = 100;
    cards.call(Cards::server, 6, sent, 4, 1);
    CHECK(stops([&] { board.run_to(services::second); }, "main memory"));
}

void full_card() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    folder.write("BIG", std::string(7990 * 1024, 'x'));
    console.world.cards[0].clear();
    CHECK(console.info() == -11);
    console.world.cards[0] = folder.path.string();
    CHECK(console.info() == -1);
    CHECK(console.free_clusters() == 9);
    const std::int32_t file = console.open("/F", 0x202);
    CHECK(console.write(file, long_text(20000)) == -3);
    CHECK(console.close(file) == -4); // it is closed already
    CHECK(console.free_clusters() == 0);
    CHECK(console.open("/D", 0x40) == -3);
    CHECK(console.by_name(15, "/BIG") == 0);
    CHECK(console.free_clusters() == 7990);
}

// The first eight clusters fit. The next transfer fails before close.
void full_card_during_replacement() {
    const Folder folder;
    folder.write("BIG", std::string(7990 * 1024, 'b'));
    folder.write("SAVE", "last complete save");
    Console ps2(folder);
    CHECK(ps2.free_clusters() == 8);
    const auto file = ps2.open("SAVE", 0x202);
    CHECK(file >= 0);
    CHECK(ps2.write(file, std::string(20000, 'x')) == services::card_error::full);
    CHECK(ps2.close(file) == services::card_error::no_entry);
    CHECK(folder.read("SAVE") == "last complete save");
    CHECK(Console(folder).load("SAVE") == "last complete save");
    (void)ps2.info();
    CHECK(ps2.by_name(15, "/BIG") == 0);
    CHECK(ps2.load("SAVE") == "last complete save");
    ps2.save("SAVE", "retry");
    CHECK(Console(folder).load("SAVE") == "retry");
}


void full_keeps_the_other_handles_and_directory() {
    const Folder f;
    f.write("BIG", std::string(7985 * 1024, 'b'));
    f.write("D/SAVE", "keep-slot");
    f.write("SAVE", "keep-root");
    f.write("OTHER", "keep-other");
    Console c(f);
    CHECK(c.by_name(12, "/D", 0, 0, 0x3000) == 0);
    const int other = c.open("/OTHER", 0x202);
    CHECK(other >= 0 && c.write(other, "new-other") == 9);
    const int reader = c.open("/SAVE", 1);
    const auto free = c.free_clusters();
    const int file = c.open("SAVE", 0x202);
    CHECK(reader >= 0 && file >= 0 && c.write(file, std::string(20000, 'x')) == -3);
    CHECK(c.close(file) == -4 && c.free_clusters() == free);
    CHECK(c.read(reader, 30) == "keep-root" && c.close(reader) == 0);
    CHECK(c.load("SAVE") == "keep-slot" && f.read("D/SAVE") == "keep-slot");
    CHECK(c.close(other) == 0 && f.read("OTHER") == "new-other");
    CHECK(c.info() == 0 && c.by_name(15, "/BIG") == 0);
    CHECK(f.read("D/SAVE") == "keep-slot" && Console(f).load("D/SAVE") == "keep-slot");
    c.save("SAVE", "retry");
    CHECK(f.read("SAVE") == "keep-root" && f.read("D/SAVE") == "retry");
}

void full_keeps_the_last_flush() {
    const Folder f;
    f.write("BIG", std::string(7989 * 1024, 'b'));
    f.write("SAVE", "old");
    Console c(f);
    const int file = c.open("SAVE", 0x202);
    const std::string complete = long_text(1350);
    CHECK(file >= 0 && c.write(file, complete) == 1350);
    CHECK(c.by_handle(10, {static_cast<std::uint32_t>(file)}) == 0);
    const auto room = c.free_clusters();
    CHECK(c.write(file, "first") == 5 && c.write(file, std::string(20000, 'x')) == -3);
    CHECK(c.free_clusters() == room && c.load("SAVE") == complete);
    const int patch = c.open("SAVE", 2);
    CHECK(patch >= 0 && c.write(patch, std::string(8192, 'a')) == 8192);
    const int reader = c.open("SAVE", 1);
    CHECK(reader >= 0 && c.write(patch, std::string(8192, 'x')) == -3);
    CHECK(c.read(reader, 9000) == complete && c.close(reader) == 0);
    CHECK(c.free_clusters() == room && c.load("SAVE") == complete);
    CHECK(c.by_name(15, "BIG") == 0 && Console(f).load("SAVE") == complete);
}

void full_keeps_the_entry() {
    const Folder f;
    f.write("A", "gap");
    f.write("BIG", std::string(7987 * 1024, 'b'));
    f.write("SAVE", "");
    Console c(f);
    CHECK(c.by_name(15, "A") == 0);
    c.main[0x3018] = 0x77;
    CHECK(c.by_name(14, "SAVE", 8, 0, 0x3000) == 0);
    const auto order = c.list("*");
    const auto room = c.free_clusters();
    const int file = c.open("SAVE", 0x202);
    CHECK(file >= 0 && c.write(file, std::string(20000, 'x')) == -3);
    CHECK(c.free_clusters() == room && c.list("*") == order);
    CHECK(c.list("SAVE").size() == 1 && services::word(c.main, 0x4018) == 0x77);
    CHECK(c.load("SAVE").empty() && c.by_name(15, "BIG") == 0);
    CHECK(Console(f).load("SAVE").empty());
}

void full_reserves_room_for_both_files() {
    const Folder f;
    f.write("A", std::string(4096, 'a'));
    f.write("B", "b");
    f.write("BIG", std::string(7993 * 1024, 'x'));
    Console c(f);
    CHECK(c.free_clusters() == 0);
    const int a = c.open("A", 0x202), b = c.open("B", 0x202);
    CHECK(a >= 0 && b >= 0);
    CHECK(c.write(b, std::string(1025, 'b')) == -3);
    CHECK(c.write(a, std::string(4097, 'a')) == -3);
    CHECK(c.free_clusters() == 0 && c.load("B") == "b");
    CHECK(c.by_name(15, "/BIG") == 0);
    CHECK(Console(f).load("A") == std::string(4096, 'a') && f.read("B") == "b");
}

void aborted_writes_stay_off_disk() {
    for (const int mode : {2, 0x202, 0}) {
        const Folder f;
        if (mode) f.write("A", "old complete");
        f.write("B", "reader");
        Console c(f);
        const int file = c.open("A", mode ? mode : 0x202);
        CHECK(file >= 0 && c.write(file, "part") == 4);
        const int reader = c.open("B", 1);
        CHECK(reader >= 0 && c.open("B", 0x202) == services::card_error::not_deleted);
        CHECK(c.close(file) == -4 && c.close(reader) == -4);
        c.save("C", "done");
        CHECK(f.read("B") == "reader" && f.read("C") == "done");
        if (mode) CHECK(c.load("A") == "old complete" && Console(f).load("A") == "old complete");
        else CHECK(!fs::exists(f.path / "A") && c.open("A", 1) == -4);
        c.save("A", "retry");
        CHECK(Console(f).load("A") == "retry");
    }
}

void full_new_file_stays_off_disk() {
    const Folder folder;
    folder.write("BIG", std::string(7990 * 1024, 'b'));
    Console c(folder);
    CHECK(c.free_clusters() == 9);
    const int file = c.open("NEW", 0x202);
    const std::string data = long_text(10240);
    CHECK(file >= 0 && c.write(file, data) == -3 && c.close(file) == -4);
    CHECK(c.free_clusters() == 0 && c.load("NEW") == data.substr(0, 8192));
    CHECK(!fs::exists(folder.path / "NEW"));
    CHECK(c.by_name(15, "/BIG") == 0 && c.free_clusters() == 7990);
    c.save("OTHER", "whole");
    CHECK(!fs::exists(folder.path / "NEW") && Console(folder).open("NEW", 1) == -4);
    c.save("NEW", data);
    CHECK(Console(folder).load("NEW") == data && folder.read("OTHER") == "whole");
}

void folder_that_cannot_be_written() {
    const Folder folder;
    Console console(folder);
    CHECK(console.format() == 0);
    fs::create_directories(folder.path / "SAVE/in the way");
    const std::int32_t file = console.open("/SAVE", 0x202);
    CHECK(console.write(file, "x") == 1);
    CHECK(console.close(file) == services::card_error::not_written);
}

// The index cannot be written while a save is being replaced. What the game does afterwards must not cost the old one.
void failed_write_does_not_cost_the_old_save() {
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    ps2.save("OLD", "the good old save");
    folder.write("_card_index.txt.new~/in the way", "");
    ps2.world.second = 13; // so that the index has something new
    CHECK(ps2.open("OLD", 0x202) == -57);
    CHECK(folder.read("OLD") == "the good old save");
    fs::remove_all(folder.path / "_card_index.txt.new~");
    CHECK(ps2.info() == -1); // looked at again
    ps2.save("OTHER", "something else");
    CHECK(folder.read("OLD") == "the good old save");
    CHECK(ps2.load("OLD") == "the good old save");
}

// Another program that has a file open and lets nobody else near it
class Lock {
public:
#ifdef _WIN32
    explicit Lock(const fs::path& path) : file_(CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr)) {
        CHECK(file_ != INVALID_HANDLE_VALUE);
    }
    ~Lock() { CloseHandle(file_); }
    static constexpr bool possible = true;

private:
    HANDLE file_;
#else
    explicit Lock(const fs::path&) {}
    ~Lock() {}
    static constexpr bool possible = false; // there, everybody who may read a file can
#endif
};

// For the game there is no card then, and nothing is lost: it says so in its own words, and the save is there again as soon as it can be read.
void unreadable_save_is_no_card() {
    if (!Lock::possible) return;
    const Folder folder;
    folder.write("SAVE", "something");
    Console ps2;
    ps2.world.cards[0] = folder.path.string();
    {
        const Lock lock(folder.path / "SAVE");
        CHECK(ps2.info() == -11);
        CHECK(ps2.open("SAVE", 1) == -12);
        CHECK(ps2.open("NEW", 0x202) == -12);
        CHECK(ps2.format() == -12);
        CHECK(ps2.info() == -11);
        CHECK(ps2.world.notes.size() == 1 && ps2.world.notes[0].find("SAVE") != std::string::npos);
        CHECK(ps2.opens_a_menu() == -11);
        CHECK(ps2.world.notes.size() == 1); // the same reason, once
    }
    CHECK(ps2.opens_a_menu() == -1);
    CHECK(ps2.load("SAVE") == "something");
    CHECK(folder.files() == 1);
}

// A virus scanner looks at a file that was just written.
void short_lock_is_waited_for() {
    if (!Lock::possible) return;
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    ps2.save("SAVE", "old");
    auto lock = std::make_unique<Lock>(folder.path / "SAVE");
    std::thread other([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        lock.reset();
    });
    ps2.save("SAVE", "new");
    other.join();
    CHECK(folder.read("SAVE") == "new");
    CHECK(ps2.world.notes.empty());
    const Lock for_ever(folder.path / "SAVE");
    const std::int32_t file = ps2.open("SAVE", 0x202);
    CHECK(ps2.write(file, "newer") == 5);
    CHECK(ps2.close(file) == -57);
    CHECK(ps2.world.notes.size() == 1 && ps2.world.notes[0].find("SAVE") != std::string::npos);
    CHECK(ps2.info() == -11); // it cannot be read either
}

// To overwrite a recording the game deletes its files one by one. A short look at the second one must not stop it there.
void short_lock_does_not_stop_the_deleting() {
    if (!Lock::possible) return;
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    ps2.save("TAPE", "a recording");
    ps2.save("TIME", "when it was made");
    auto lock = std::make_unique<Lock>(folder.path / "TIME");
    std::thread other([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        lock.reset();
    });
    const std::int32_t first = ps2.by_name(15, "/TAPE"), second = ps2.by_name(15, "/TIME");
    other.join();
    CHECK(first == 0 && second == 0);
    CHECK(!fs::exists(folder.path / "TAPE") && !fs::exists(folder.path / "TIME"));
    CHECK(ps2.world.notes.empty());
}

void locked_save_cannot_be_deleted() {
    if (!Lock::possible) return;
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    ps2.save("SAVE", "old");
    {
        const Lock lock(folder.path / "SAVE");
        CHECK(ps2.by_name(15, "/SAVE") == -57);
    }
    CHECK(ps2.info() == -1);
    CHECK(ps2.load("SAVE") == "old");
    CHECK(ps2.by_name(15, "/SAVE") == 0);
    CHECK(!fs::exists(folder.path / "SAVE"));
}

// Somebody copies saves into the folder while the game runs.
void saves_that_come_while_the_game_runs() {
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    CHECK(ps2.open("GAME", 0x40) == 0);
    ps2.save("/GAME/A", "of this game");
    CHECK(ps2.info() == 0);
    // The game's menu is open and has seen the list: what the game writes now must not go over the new ones.
    folder.write("GAME/B", "from elsewhere");
    const std::int32_t file = ps2.open("/GAME/B", 0x202);
    CHECK(ps2.write(file, "empty") == 5);
    CHECK(ps2.close(file) == -57);
    CHECK(folder.read("GAME/B") == "from elsewhere");
    CHECK(ps2.info() == -1);
    CHECK(ps2.load("/GAME/B") == "from elsewhere");
    ps2.save("/GAME/B", "saved over"); // now the game knows it
    CHECK(folder.read("GAME/B") == "saved over");
    // A whole folder in the way of a new one
    folder.write("OTHER/C", "from elsewhere");
    CHECK(ps2.open("OTHER", 0x40) == -57);
    CHECK(ps2.info() == -1);
    CHECK(ps2.load("/OTHER/C") == "from elsewhere");
    // While no menu is open: the next one shows them.
    folder.write("GAME/D", "from elsewhere");
    CHECK(ps2.opens_a_menu() == -1);
    CHECK(ps2.info() == 0);
    CHECK(ps2.load("/GAME/D") == "from elsewhere");
    CHECK(ps2.opens_a_menu() == 0); // nothing has changed any more
    fs::remove(folder.path / "GAME/D");
    CHECK(ps2.opens_a_menu() == -1);
    CHECK(ps2.open("/GAME/D", 1) == -4);
    // Not while a file is open: its place could be another one afterwards.
    const std::int32_t open = ps2.open("/GAME/A", 1);
    folder.write("GAME/E", "from elsewhere");
    CHECK(ps2.opens_a_menu() == 0);
    CHECK(ps2.read(open, 100) == "of this game");
    CHECK(ps2.close(open) == 0);
    CHECK(ps2.opens_a_menu() == -1);
}

// The folder lies on a drive or in a network that is away. That is no empty card, which the game would offer to format.
void drive_that_is_away() {
    const Folder folder;
    const auto drive = folder.path / "drive", away = folder.path / "away";
    folder.write("drive/card1/SAVE", "good");
    Console ps2;
    ps2.world.cards[0] = (drive / "card1").string();
    CHECK(ps2.info() == -1);
    fs::rename(drive, away);
    CHECK(ps2.opens_a_menu() == -11);
    CHECK(ps2.format() == -12);
    fs::rename(away, drive);
    CHECK(ps2.opens_a_menu() == -1);
    CHECK(ps2.load("SAVE") == "good");
    ps2.world.cards[0] = (drive / "card2").string(); // the drive is there, and has no such card yet
    CHECK(ps2.info() == -2);
}

// The game counts the files of its directories: one more, and it takes the place of a film for a free one.
void files_of_windows_are_not_shown() {
    const Folder folder;
    {
        Console ps2(folder);
        CHECK(ps2.format() == 0);
        CHECK(ps2.open("FILM", 0x40) == 0);
        ps2.save("/FILM/DATA", "film");
    }
    folder.write("FILM/desktop.ini", "x");
    folder.write("FILM/Thumbs.db", "x");
    folder.write("FILM/.DS_Store", "x");
    folder.write("FILM/~$DATA", "x");
    folder.write(".tmp.drivedownload/part", "x");
    Console ps2(folder);
    CHECK(ps2.list("/FILM/*") == (std::vector<std::string>{".", "..", "DATA"}));
    CHECK(ps2.list("*") == std::vector<std::string>{"FILM"});
    CHECK(ps2.by_name(15, "/FILM/DATA") == 0);
    CHECK(folder.read("FILM/desktop.ini") == "x");
    CHECK(ps2.by_name(15, "/FILM") == 0);
    CHECK(!fs::exists(folder.path / "FILM"));
    folder.write("alone/desktop.ini", "x"); // still a folder of its own
    const Folder empty;
    empty.write("desktop.ini", "x");
    Console other;
    other.world.cards[0] = empty.path.string();
    CHECK(other.info() == -2); // new
}

void last_file_of_a_full_card_is_there_again() {
    const Folder folder;
    std::uint32_t room = 0;
    {
        Console ps2(folder);
        CHECK(ps2.format() == 0);
        ps2.save("A", "a"); // the first of two entries in a cluster
        room = ps2.free_clusters();
    }
    // The second entry is free, so a file may take all that is left.
    folder.write("B", std::string(std::size_t{room} * 1024, 'b'));
    Console ps2(folder);
    CHECK(ps2.list("*") == (std::vector<std::string>{"A", "B"}));
    CHECK(ps2.free_clusters() == 0);
}

// "~" is not what the card would call it in the folder, but the file came from somewhere else.
void foreign_name_stays_until_close() {
    const Folder folder;
    folder.write("SAVE~1", "from elsewhere");
    Console ps2(folder);
    const std::int32_t file = ps2.open("SAVE~1", 0x202);
    CHECK(file >= 0);
    CHECK(folder.read("SAVE~1") == "from elsewhere");
    CHECK(ps2.write(file, "new") == 3);
    CHECK(ps2.close(file) == 0);
    CHECK(folder.read("SAVE~1") == "new");
    CHECK(folder.files() == 2);
}

// A stroke at the end finds the file, but the new one gets what stands behind it: nothing.
void replaced_under_an_empty_name() {
    const Folder folder;
    std::vector<std::string> names;
    {
        Console ps2(folder);
        CHECK(ps2.format() == 0);
        ps2.save("NAME", "old");
        ps2.save("/NAME/", "new");
        names = ps2.list("*");
    }
    CHECK(names == std::vector<std::string>{""});
    CHECK(Console(folder).list("*") == names);
}

void index_files_of_pcsx2_are_not_shown() {
    const Folder folder;
    folder.write("_pcsx2_superblock", "x");
    folder.write("GAME/_pcsx2_index", "x");
    folder.write("GAME/SAVE", "y");
    {
        Console ps2(folder);
        CHECK(ps2.list("/GAME/*") == (std::vector<std::string>{".", "..", "SAVE"}));
        CHECK(ps2.by_name(15, "/GAME/SAVE") == 0);
        CHECK(folder.read("GAME/_pcsx2_index") == "x");
        CHECK(ps2.by_name(15, "/GAME") == 0);
    }
    CHECK(!fs::exists(folder.path / "GAME"));
    CHECK(folder.read("_pcsx2_superblock") == "x");
}

// The program goes on with another folder that holds the same (the way back after a stop): nothing changes for the game.
// The menu is still open. Both writers know the same slot and file length.
void stale_writer_during_replacement() {
    const Folder folder;
    folder.write("SAVE", "original");
    Console stale(folder), first(folder);
    const auto file = stale.open("SAVE", 0x202);
    CHECK(file >= 0 && stale.write(file, "outdated") == 8);
    const auto time = fs::last_write_time(folder.path / "SAVE");
    first.save("SAVE", "winner!!");
    fs::last_write_time(folder.path / "SAVE", time);
    CHECK(stale.close(file) == services::card_error::not_written);
    CHECK(folder.read("SAVE") == "winner!!");
    CHECK(stale.info() == services::card_error::changed && stale.load("SAVE") == "winner!!");
    stale.save("SAVE", "retry");
    CHECK(Console(folder).load("SAVE") == "retry");
}

void stale_deletion() {
    const Folder folder;
    folder.write("SAVE", "original");
    Console stale(folder), first(folder);
    first.save("SAVE", "winner!!");
    CHECK(stale.by_name(15, "/SAVE") == services::card_error::not_written);
    CHECK(folder.read("SAVE") == "winner!!");
    CHECK(stale.info() == services::card_error::changed && stale.load("SAVE") == "winner!!");
    CHECK(stale.by_name(15, "/SAVE") == 0);
}
void stale_format_checks_all_files() {
    const Folder f;
    f.write("A", "a");
    f.write("Z", "z");
    Console c(f);
    f.write("A", "w");
    CHECK(c.format() == services::card_error::not_written);
    CHECK(f.read("A") == "w" && f.read("Z") == "z");
    CHECK(!fs::exists(f.path / CardFolder::index_name));
    CHECK(c.info() == -1 && c.load("A") == "w");
}

void stale_last_file_blocks_the_first_write() {
    const Folder f;
    f.write("A", "a");
    f.write("Z", "z");
    CardFolder card;
    CHECK(card.load(f.path, {}));
    for (int i = 2; i <= 3; ++i) {
        auto& file = card.content(card.entry({0, i}).content);
        file.bytes[0] = 'n';
        ++file.version;
    }
    f.write("Z", "w");
    CHECK(!card.save({}) && f.read("A") == "a" && f.read("Z") == "w");
    CHECK(!fs::exists(f.path / CardFolder::index_name));
}

void stale_rename() {
    for (int where = 0; where < 3; ++where) {
        const Folder f;
        f.write("TEMP", "temp");
        Console c(f);
        if (where == 0) f.write("SAVE", "winner");
        if (where == 1) f.write("TEMP", "kept");
        if (where == 2) Console(f).save("SAVE", "winner");
        const auto index = f.read(CardFolder::index_name);
        std::memcpy(&c.main[0x3020], "SAVE", 5);
        CHECK(c.by_name(14, "TEMP", 0x10, 0, 0x3000) == -57);
        CHECK(f.read("TEMP") == (where == 1 ? "kept" : "temp"));
        CHECK(where == 1 ? !fs::exists(f.path / "SAVE") : f.read("SAVE") == "winner");
        CHECK(f.read(CardFolder::index_name) == index);
    }
}

void stale_create_keeps_the_index() {
    const Folder f;
    f.write("OTHER", "keep");
    Console stale(f);
    Console(f).save("SAVE", "winner");
    const auto index = f.read(CardFolder::index_name);
    CHECK(index.find("\nSAVE\n") != std::string::npos);
    const int file = stale.open("SAVE", 0x202);
    CHECK(file >= 0 && stale.write(file, "loser") == 5);
    CHECK(f.read(CardFolder::index_name) == index);
    CHECK(stale.close(file) == -57 && f.read("SAVE") == "winner");
    CHECK(f.read(CardFolder::index_name) == index);
}

void stale_index_only() {
    const Folder f;
    Console c(f);
    CHECK(c.format() == 0);
    c.save("SAVE", "original");
    const int file = c.open("SAVE", 0x202);
    CHECK(file >= 0 && c.write(file, "outdated") == 8);
    const auto time = fs::last_write_time(f.path / CardFolder::index_name);
    auto index = f.read(CardFolder::index_name);
    CHECK(!index.empty());
    index[index.size() - 2] = '5';
    f.write(CardFolder::index_name, index);
    fs::last_write_time(f.path / CardFolder::index_name, time);
    CHECK(c.close(file) == -57 && f.read("SAVE") == "original");
    CHECK(f.read(CardFolder::index_name) == index);
}

void stale_directory_rename() {
    for (const bool added : {false, true}) {
        const Folder f;
        f.write("D/A", "original");
        Console c(f);
        f.write(added ? "D/OTHER" : "D/A", "external");
        std::memcpy(&c.main[0x3020], "MOVED", 6);
        CHECK(c.by_name(14, "/D", 0x10, 0, 0x3000) == -57);
        CHECK(f.read(added ? "D/OTHER" : "D/A") == "external");
        CHECK(!fs::exists(f.path / "MOVED"));
    }
}

void rename_while_writing() {
    const Folder f;
    f.write("D/A", "old");
    Console c(f);
    const int file = c.open("/D/A", 0x202);
    CHECK(file >= 0 && c.write(file, "new") == 3);
    std::memcpy(&c.main[0x3020], "MOVED", 6);
    CHECK(c.by_name(14, "/D", 0x10, 0, 0x3000) == 0);
    CHECK(f.read("MOVED/A") == "old");
    CHECK(c.close(file) == 0 && Console(f).load("MOVED/A") == "new");
}

void queued_renames() {
    const Folder f;
    f.write("A", "old");
    CardFolder card;
    CHECK(card.load(f.path, {}));
    card.rename({0, 2}, "B");
    card.rename({0, 2}, "C");
    CHECK(card.save({}));
    CHECK(f.read("C") == "old" && !fs::exists(f.path / "A") && !fs::exists(f.path / "B"));
    CHECK(Console(f).load("C") == "old");
}

void rename_only_case() {
    const Folder f;
    f.write("SAVE", "old");
    Console c(f);
    std::memcpy(&c.main[0x3020], "save", 5);
    CHECK(c.by_name(14, "SAVE", 0x10, 0, 0x3000) == 0);
    CHECK(Console(f).load("save") == "old");
}

void stale_change_stops_a_rename() {
    const Folder f;
    f.write("A", "a");
    f.write("Z", "z");
    CardFolder card;
    CHECK(card.load(f.path, {}));
    card.rename({0, 2}, "B");
    auto& last = card.content(card.entry({0, 3}).content);
    last.bytes[0] = 'n';
    ++last.version;
    f.write("Z", "w");
    CHECK(!card.save({}));
    CHECK(f.read("A") == "a" && !fs::exists(f.path / "B") && f.read("Z") == "w");
    CHECK(!fs::exists(f.path / CardFolder::index_name));
}

void unindexed_file_changed_in_place() {
    const Folder f;
    f.write("SAVE", "original");
    Console c(f);
    const auto time = fs::last_write_time(f.path / "SAVE");
    const int file = c.open("SAVE", 2);
    CHECK(file >= 0 && c.write(file, "new") == 3);
    f.write("SAVE", "external");
    fs::last_write_time(f.path / "SAVE", time);
    CHECK(c.close(file) == -57 && f.read("SAVE") == "external");
    CHECK(!fs::exists(f.path / CardFolder::index_name));
}

void stale_delete_with_same_timestamp() {
    const Folder f;
    f.write("SAVE", "original");
    Console c(f);
    const auto time = fs::last_write_time(f.path / "SAVE");
    f.write("SAVE", "external");
    fs::last_write_time(f.path / "SAVE", time);
    CHECK(c.by_name(15, "SAVE") == -57 && f.read("SAVE") == "external");
    CHECK(!fs::exists(f.path / CardFolder::index_name));
}

void folder_that_has_moved() {
    const Folder copy, real;
    Console ps2(copy);
    CHECK(ps2.format() == 0);
    ps2.save("/NAME", "old");
    CHECK(ps2.info() == 0);
    fs::copy(copy.path, real.path, fs::copy_options::recursive);
    ps2.world.moved_from = copy.path.string();
    ps2.world.cards[0] = real.path.string();
    const int before = ps2.world.written;
    CHECK(ps2.info() == 0); // and not "another card"
    ps2.save("/NAME", "new");
    CHECK(ps2.world.written > before);
    CHECK(real.read("NAME") == "new" && copy.read("NAME") == "old");
    ps2.world.moved_from.clear();
    ps2.world.cards[0] = copy.path.string();
    CHECK(ps2.info() == services::card_error::changed); // this one is another card
}

// A call that cannot be carried out here. A player's game gets an error, and never the answer of the call before, which has
// said that all is well: it would take a save for written that is not.
void call_that_fails() {
    const Folder folder;
    Console ps2(folder);
    CHECK(ps2.format() == 0);
    const std::int32_t file = ps2.open("/NAME", 0x202);
    CHECK(file >= 0 && ps2.write(file, "new") == 3);
    ae3::oddities.go_on({});
    ps2.world.refuses = true;
    CHECK(ps2.write(file, "more") == services::card_error::not_ready);
    CHECK(ps2.close(file) == services::card_error::not_ready && ps2.info() == services::card_error::no_card);
    ps2.world.refuses = false;
    CHECK(ps2.info() == 0 && ps2.by_handle(0x77, {}) == 0); // the original does this for a function that it does not have
    CHECK(ps2.open("/OTHER", 1) == services::card_error::no_entry && ps2.by_handle(0x77, {}) == services::card_error::no_entry);
    ae3::oddities.be_strict();
    ps2.world.refuses = true;
    bool ends = false;
    try {
        (void)ps2.info();
    } catch (const std::runtime_error&) {
        ends = true;
    }
    CHECK(ends);
}

} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"names in the computer's folder", names},
        {"no card", no_card},
        {"a new card", new_card},
        {"saves are plain files", saves_are_plain_files},
        {"the old save stays until the new one is closed", old_save_stays_until_close},
        {"saves that were cut off", cut_off_saves_are_cleared_away},
        {"folder without index, or with an old one", folder_without_or_with_an_old_index},
        {"attributes, times and new names", attributes_survive},
        {"names that look the same to Windows", names_that_look_the_same},
        {"the ends of a read", ends_of_a_read},
        {"one call after the other", one_after_the_other},
        {"what is not there stops with a message", stops_with_a_message},
        {"a full card", full_card},
        {"full card during replacement", full_card_during_replacement},
        {"full keeps the other handles and directory", full_keeps_the_other_handles_and_directory},
        {"full keeps the last flush", full_keeps_the_last_flush},
        {"full keeps the entry", full_keeps_the_entry},
        {"full reserves room for both files", full_reserves_room_for_both_files},
        {"aborted writes stay off disk", aborted_writes_stay_off_disk},
        {"a full new file stays off disk", full_new_file_stays_off_disk},
        {"a folder that cannot be written", folder_that_cannot_be_written},
        {"a failed write does not cost the old save", failed_write_does_not_cost_the_old_save},
        {"a save that cannot be read", unreadable_save_is_no_card},
        {"a locked save cannot be deleted", locked_save_cannot_be_deleted},
        {"a save that is locked for a moment is deleted", short_lock_does_not_stop_the_deleting},
        {"a file that is locked for a moment", short_lock_is_waited_for},
        {"saves that come while the game runs", saves_that_come_while_the_game_runs},
        {"a drive that is away", drive_that_is_away},
        {"files of Windows", files_of_windows_are_not_shown},
        {"the last file of a full card", last_file_of_a_full_card_is_there_again},
        {"a name from elsewhere", foreign_name_stays_until_close},
        {"a file replaced under an empty name", replaced_under_an_empty_name},
        {"index files of PCSX2", index_files_of_pcsx2_are_not_shown},
        {"stale writer during replacement", stale_writer_during_replacement},
        {"stale deletion", stale_deletion},
        {"stale format checks all files", stale_format_checks_all_files},
        {"stale last file blocks the first write", stale_last_file_blocks_the_first_write},
        {"stale rename", stale_rename},
        {"stale create keeps the index", stale_create_keeps_the_index},
        {"stale index only", stale_index_only},
        {"stale directory rename", stale_directory_rename},
        {"rename while writing", rename_while_writing},
        {"queued renames", queued_renames},
        {"rename only case", rename_only_case},
        {"stale change stops a rename", stale_change_stops_a_rename},
        {"unindexed file changed in place", unindexed_file_changed_in_place},
        {"stale delete with same timestamp", stale_delete_with_same_timestamp},
        {"a folder that has moved", folder_that_has_moved},
        {"a call that fails", call_that_fails},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& e) {
            ++failed;
            std::printf("%s: %s\n", name, e.what());
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed != 0;
}
