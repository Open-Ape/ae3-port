// FILE3 and the ISO 9660 directory without anything from the game's disc: the test makes its own archive and its own
// image. FILE, the earlier module of the Japanese disc, goes through the same tests and has some of its own.
#include "board.h"
#include "check.h"
#include "device_file.h"
#include "file3.h"
#include "file3_archive.h"
#include "iso.h"
#include "modules.h"
#include "processor.h"

#include <cstdio>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <tuple>
#include <utility>

namespace {

using namespace services;
using tests::ArchiveFile;
using tests::load_request;
using tests::MadeArchive;
using tests::open_request;
using tests::request;
using Format = File3::Format;

Format format = Format::file3; // the module that the present test is about

constexpr std::uint32_t ring_bytes = 0x2000, buffer_sectors = 128, answer_number = 1, request_number = 1;

class Disc : public ae3::Outside {
public:
    std::uint32_t failures = 0, reads = 0;
    std::vector<std::string> notes;

    // A file of a mod. Its contents follow from their place, as everything on this disc: MadeArchive::content() knows them.
    ArchiveFile add(const std::string& path, std::uint32_t size, bool the_disc_has_it = false, std::uint32_t sector = 0) {
        const auto handle = first_added_handle + static_cast<std::int32_t>(added_.size());
        added_.push_back({path, sector ? sector : free_, size});
        free_ += size / 2048 + 2;
        if (!the_disc_has_it) new_in_[path.substr(0, path.rfind('/'))].push_back(handle);
        return added_.back();
    }
    void forget() { added_.clear(); }
    std::set<std::int32_t> broken; // handles

    std::optional<AddedFile> added_file(std::string_view path) override {
        for (std::size_t i = 0; i < added_.size(); ++i)
            if (added_[i].path == path) return added_file(first_added_handle + static_cast<std::int32_t>(i));
        return {};
    }
    std::optional<AddedFile> added_file(std::int32_t handle) override {
        const auto i = static_cast<std::size_t>(handle - first_added_handle);
        if (i >= added_.size() || broken.contains(handle)) return {};
        return AddedFile{handle, MadeArchive::begin + added_[i].sector, added_[i].size};
    }
    std::string_view added_name(std::int32_t handle) override {
        const auto i = static_cast<std::size_t>(handle - first_added_handle);
        return i < added_.size() ? std::string_view(added_[i].path) : std::string_view();
    }
    std::span<const std::int32_t> added_in(std::string_view directory) override {
        const auto found = new_in_.find(directory);
        return found == new_in_.end() ? std::span<const std::int32_t>() : found->second;
    }
    void note(const std::string& line) override { notes.push_back(line); }

    std::uint32_t disc_sectors() override { return 1u << 20; }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        ++reads;
        if (failures) { --failures; return false; }
        MadeArchive::read(sector, count, to);
        return true;
    }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2006, 1, 1, 0, 0, 0}; }
    std::string card_folder(unsigned) override { return {}; }

private:
    std::vector<ArchiveFile> added_;
    std::map<std::string, std::vector<std::int32_t>, std::less<>> new_in_;
    std::uint32_t free_ = 100000; // sector, far behind the archive
};

Timing timing(bool like_the_console) {
    Timing timing;
    timing.like_the_console = like_the_console;
    return timing;
}

const MadeArchive& archive() {
    static const MadeArchive made({{"readme.txt", 0, 100}, {"empty.bin", 0, 0}, {"sound/bgm/first.bin", 0, 700001},
        {"sound/bgm/second.bin", 0, 300000},
                                   {"sound/list.dat", 0, 4096}, {"stage/a/map.bin", 0, 65536}, {"stage/b/map.bin", 0,
                                       12345}});
    return made;
}
const ArchiveFile& file(const std::string& path) {
    for (const ArchiveFile& candidate : archive().files())
        if (candidate.path == path) return candidate;
    throw std::runtime_error("no " + path);
}

struct Answer {
    std::uint32_t request, client, id;
    std::int32_t result;
    std::uint32_t ring, done, status_target, mode, size;
    std::uint64_t cycle;
};

// The main processor: writes requests into the ring, keeps what arrives.
class Game {
public:
    explicit Game(bool like_the_console = false, bool connect = true)
        : Game(timing(like_the_console), connect) {}
    explicit Game(Timing times, bool connect = true)
        : board(disc, times), drive(board), file3(std::make_unique<File3>(board, drive, "", format)),
          main_memory(16u << 20) {
        index = board.heap().allocate(static_cast<std::uint32_t>(archive().index().size()));
        std::ranges::copy(archive().index(), board.memory(index,
            static_cast<std::uint32_t>(archive().index().size())).begin());
        if (connect) {
            tell_registers();
            run();
            CHECK(ring != 0);
        }
    }
    void tell(std::uint32_t which, std::uint32_t value) { CHECK(file3->command(File3::set_register, words({which,
        value}), 0, 0)); }
    void tell_registers() {
        tell(File3::archive_sector, MadeArchive::begin);
        tell(File3::index_address, index);
        tell(File3::answer_command, answer_number);
        tell(File3::request_command, request_number);
        tell(File3::ring_bytes, ring_bytes);
        tell(File3::buffer_sectors, buffer_sectors);
        tell(File3::ready, 1);
    }
    void put_request(const Bytes& packet) {
        if (place + packet.size() > ring_bytes) {
            Bytes filler(16);
            put(filler, 0, ring_bytes - place);
            write(filler, ring_bytes - place);
        }
        write(packet, static_cast<std::uint32_t>(packet.size()));
    }
    // Gives the id by which the answers are found.
    std::uint32_t ask(std::uint32_t number, std::initializer_list<std::uint32_t> values, const std::string& path = {},
        std::size_t path_at = 32) {
        put_request(request(number, 0x1000 + ids % 16 * 16, ids + 1, values, path, path_at));
        return ++ids;
    }
    std::uint32_t ask_open(const std::string& path, std::uint32_t from = 0, std::uint32_t end = 0) {
        put_request(open_request(format, 0x1000 + ids % 16 * 16, ids + 1, 4, path, from, end));
        return ++ids;
    }
    std::uint32_t ask_load(const tests::Loaded& what, const std::string& path) {
        put_request(load_request(0x1000 + ids % 16 * 16, ids + 1, what, 4, path));
        return ++ids;
    }
    void take() {
        for (const auto& event : board.take_events()) {
            if (event.kind == ClockBoard::Event::Kind::copy) {
                CHECK(event.address + event.data.size() <= main_memory.size());
                std::ranges::copy(event.data, main_memory.begin() + event.address);
                order.push_back('d');
            } else if (event.number == File3::set_register) {
                if (word(event.data, 0) == File3::buffer_sectors) ring = word(event.data, 4);
                order.push_back('r');
            } else {
                const View p = event.data;
                answers.push_back({word(p, 4), word(p, 8), word(p, 12), static_cast<std::int32_t>(word(p, 16)), word(p,
                    20) - ring,
                                   word(p, 24), word(p, 28), word(p, 32), word(p, 40), event.cycle});
                order.push_back('a');
            }
        }
    }
    void run() {
        while (board.next_event() != ~std::uint64_t{0}) board.run_to(board.next_event());
        take();
    }
    std::vector<Answer> answers_to(std::uint32_t id) const {
        std::vector<Answer> result;
        for (const Answer& answer : answers)
            if (answer.id == id) result.push_back(answer);
        return result;
    }
    std::int32_t result(std::uint32_t id) const {
        const auto found = answers_to(id);
        CHECK(found.size() == 1);
        CHECK(found[0].done == 1);
        return found[0].result;
    }
    std::int32_t open(const std::string& path, std::uint32_t from = 0, std::uint32_t end = 0) {
        const auto id = ask_open(path, from, end);
        run();
        return result(id);
    }
    // The sum of the pieces, checked for the protocol: the first answer says 0, only the last one "done".
    std::int32_t finished(std::uint32_t id) const {
        const auto found = answers_to(id);
        CHECK(found.size() >= 2);
        CHECK(found[0].result == 0 && found[0].done == 0);
        std::int32_t sum = 0;
        for (std::size_t i = 1; i < found.size(); ++i) {
            CHECK(found[i].done == (i + 1 == found.size()));
            CHECK(found[i].result >= 0);
            sum += found[i].result;
        }
        return sum;
    }
    bool holds(std::uint32_t address, const Bytes& data) const { return std::equal(data.begin(), data.end(),
        main_memory.begin() + address); }

    Disc disc;
    ClockBoard board;
    Drive drive;
    std::unique_ptr<File3> file3;
    Bytes main_memory;
    std::uint32_t index = 0, ring = 0, place = 0, ids = 0;
    std::vector<Answer> answers;
    std::string order; // r: register, d: data, a: answer

private:
    void write(const Bytes& packet, std::uint32_t bytes) {
        const std::uint32_t at = ring + place;
        std::ranges::copy(packet, board.memory(at, static_cast<std::uint32_t>(packet.size())).begin());
        place = (place + bytes) % ring_bytes;
        CHECK(file3->command(request_number, {}, at, bytes));
    }
};

template <typename Work>
std::string message_of(Work work) {
    try {
        work();
    } catch (const std::exception& e) {
        return e.what();
    }
    return {};
}

void connects() {
    Game game(false, false);
    CHECK(!game.file3->command(request_number, {}, 0, 16)); // nobody listens yet
    game.tell(File3::ring_bytes, ring_bytes);
    game.run();
    CHECK(game.order.empty());
    game.tell_registers();
    CHECK(game.order.empty()); // it looks once in a picture
    game.run();
    CHECK(game.order == "rr");
    CHECK(game.ring % 256 == (format == Format::file ? 888u : 1080u) % 256); // the original's own state lies in front
    CHECK(!game.file3->command(2, {}, 0, 0));
}

void no_memory() {
    Game game(false, false);
    game.tell_registers();
    game.tell(File3::buffer_sectors, 2000);
    game.run();
    CHECK(game.order == "rr" && game.ring == 0);
    CHECK(!game.file3->command(request_number, {}, 0, 16));
}

void version() {
    Game game;
    const auto id = game.ask(1, {});
    game.run();
    CHECK(game.result(id) == (format == Format::file ? 0x103 : 0x105));
    CHECK(game.answers[0].ring == 32 && game.answers[0].request == 1 && game.answers[0].client == 0x1000);
}

void reads_a_file() {
    Game game;
    const ArchiveFile first = file("sound/bgm/first.bin");
    const std::int32_t handle = game.open("/sound//bgm/first.bin");
    CHECK(handle == 0);
    game.order.clear();
    const auto id = game.ask(7, {0, 0x100000, first.size + 1000, 0});
    game.run();
    CHECK(game.finished(id) == static_cast<std::int32_t>(first.size) || !"the end of the file ends the read");
    CHECK(game.holds(0x100000, MadeArchive::content(first, 0, first.size)));
    CHECK(game.order.find("dd") == std::string::npos); // each piece of data has its answer behind it
    const auto end = game.ask(7, {0, 0x100000, 16, 0});
    game.run();
    CHECK(game.finished(end) == 0);
    const auto close = game.ask(4, {0});
    game.run();
    CHECK(game.result(close) == 0);
}

void errors() {
    Game game;
    CHECK(game.open("sound/bgm/third.bin") == -2);
    CHECK(game.open("sound/bgm") == -2);
    const auto bad = {game.ask(4, {5}), game.ask(6, {5, 0, 0}), game.ask(8, {5}), game.ask(13, {5, 1}), game.ask(7, {5,
        0, 1, 0})};
    game.run();
    for (const auto id : bad) CHECK(game.result(id) == -9);
    const auto nobody = game.ask(5, {}); // nothing to cancel: no answer
    const auto unknown = game.ask(2, {}), nothing = game.ask(12, {});
    game.run();
    CHECK(game.answers_to(nobody).empty() && game.answers_to(unknown).empty());
    CHECK(game.result(nothing) == 0);
}

void sixteen_files() {
    Game game;
    for (int i = 0; i < 16; ++i) CHECK(game.open("sound/bgm/first.bin") == i);
    CHECK(game.open("sound/bgm/first.bin") == -24);
    const ArchiveFile first = file("sound/bgm/first.bin");
    std::vector<std::uint32_t> ids;
    for (std::uint32_t i = 0; i < 16; ++i) ids.push_back(game.ask(7, {i, 0x100000 + i * 0x20000, 0x10000 + i, 0}));
    game.run();
    for (std::uint32_t i = 0; i < 16; ++i) {
        CHECK(game.finished(ids[i]) == static_cast<std::int32_t>(0x10000 + i));
        CHECK(game.holds(0x100000 + i * 0x20000, MadeArchive::content(first, 0, 0x10000 + i)));
    }
    game.ask(4, {7});
    CHECK(game.open("sound/bgm/second.bin") == 7); // the lowest free one
}

// Forward over what has been read ahead: the only seek for which the original's buffer is always right.
void any_size() {
    std::mt19937 random(7);
    const auto below = [&](std::uint32_t end) { return static_cast<std::uint32_t>(random()) % end; };
    for (const bool like_the_console : {false, true}) {
        Game game(like_the_console);
        const char* names[] = {"sound/bgm/first.bin", "sound/bgm/second.bin", "stage/a/map.bin", "stage/b/map.bin"};
        for (int i = 0; i < 4; ++i) CHECK(game.open(names[i]) == i);
        struct Wanted { std::uint32_t id, target; Bytes data; };
        std::uint32_t places[4]{};
        for (int round = 0; round < 200; ++round) {
            std::vector<Wanted> wanted;
            for (std::uint32_t handle = 0; handle < 4; ++handle) {
                const ArchiveFile of = file(names[handle]);
                std::uint32_t& place = places[handle];
                if (of.size - place < 100) { // the next round opens it again, with the same handle
                    game.ask(4, {handle});
                    CHECK(game.open(names[handle]) == static_cast<std::int32_t>(handle));
                    place = 0;
                }
                if (below(3) == 0) {
                    const std::uint32_t skip = below(std::min(of.size - place, 8000u));
                    game.ask(6, {handle, skip, 1});
                    place += skip;
                }
                const std::uint32_t size = 1 + below(std::min(of.size - place, below(2) ? 100000u : 3000u)),
                    target = 0x100000 + handle * 0x80000;
                wanted.push_back({game.ask(7, {handle, target, size, 0}), target, MadeArchive::content(of, place,
                    size)});
                place += size;
                game.board.run_to(game.board.now() + below(3) * millisecond); // also while the drive is busy
            }
            game.run();
            for (const Wanted& w : wanted) {
                CHECK(game.finished(w.id) == static_cast<std::int32_t>(w.data.size()));
                CHECK(game.holds(w.target, w.data));
            }
            game.answers.clear();
        }
    }
}

void seeks() {
    Game game;
    CHECK(game.open("stage/a/map.bin") == 0);
    const auto a = game.ask(6, {0, 5000, 0}), b = game.ask(6, {0, 3000, 1}), c = game.ask(6, {0, 77, 2});
    game.run();
    CHECK(game.result(a) == 5000 && game.result(b) == 8000 && game.result(c) == 8000);
}

void loads_and_closes() {
    Game game;
    const ArchiveFile map = file("stage/b/map.bin");
    const auto whole = game.ask(11, {0x100000, 0, map.size, 4}, map.path), part = game.ask(11, {0x200000, 4096, 100,
        4}, map.path);
    const auto missing = game.ask(11, {0x200000, 0, 100, 4}, "stage/c/map.bin");
    game.run();
    CHECK(game.finished(whole) == static_cast<std::int32_t>(map.size) && game.finished(part) == 100);
    CHECK(game.holds(0x100000, MadeArchive::content(map, 0, map.size)) && game.holds(0x200000,
        MadeArchive::content(map, 4096, 100)));
    CHECK(game.result(missing) == -2);
    CHECK(game.answers_to(whole)[0].request == 11 && game.answers_to(whole)[1].request == 7);
    CHECK(game.open("/readme.txt") == 0); // no handle is left over
}

void into_the_second_memory() {
    Game game;
    const ArchiveFile map = file("stage/a/map.bin");
    const std::uint32_t target = game.board.heap().allocate(0x10000);
    const auto id = game.ask_load({target, 0, map.size, true}, map.path);
    game.order.clear();
    game.run();
    CHECK(game.finished(id) == static_cast<std::int32_t>(map.size));
    CHECK(game.order.find('d') == std::string::npos);
    CHECK(std::ranges::equal(game.board.memory(target, map.size), MadeArchive::content(map, 0, map.size)));
}

// A read can do it with both modules.
void reads_into_the_second_memory() {
    Game game;
    const ArchiveFile map = file("stage/a/map.bin");
    const std::uint32_t target = game.board.heap().allocate(0x10000);
    CHECK(game.open(map.path) == 0);
    game.order.clear();
    const auto id = game.ask(7, {0, target, 5000, 1});
    game.run();
    CHECK(game.finished(id) == 5000 && game.order.find('d') == std::string::npos);
    CHECK(std::ranges::equal(game.board.memory(target, 5000), MadeArchive::content(map, 0, 5000)));
}

// FILE has no such flag in its load, and drops the top bit of the size as FILE3 does.
void earlier_load_goes_to_the_main_memory() {
    Game game;
    const ArchiveFile map = file("stage/a/map.bin");
    const auto id = game.ask_load({0x100000, 0, map.size, true}, map.path), top = game.ask_load({0x200000, 100, 5000 | 1u << 31}, map.path);
    game.run();
    CHECK(game.finished(id) == static_cast<std::int32_t>(map.size) && game.finished(top) == 5000);
    CHECK(game.holds(0x100000, MadeArchive::content(map, 0, map.size)) && game.holds(0x200000, MadeArchive::content(map, 100, 5000)));
}

// The packet of FILE has its path where FILE3 has the end of the part, and its flags where FILE3 has the begin.
void earlier_open_takes_the_whole_file() {
    Game game;
    const ArchiveFile song = file("sound/bgm/second.bin");
    const Bytes packet = open_request(format, 0x1000, 1, 4, song.path);
    CHECK(word(packet, 24) == 4 && text(packet, 28, 100) == song.path && packet.size() == 64);
    CHECK(open_request(format, 0x1000, 1, 4, "abc").size() == 32 && open_request(format, 0x1000, 1, 4, "abcd").size() == 48); // as in func_001DBD6C
    CHECK(game.open(song.path) == 0);
    const auto id = game.ask(7, {0, 0x100000, song.size + 5, 0});
    game.run();
    CHECK(game.finished(id) == static_cast<std::int32_t>(song.size));
    CHECK(game.holds(0x100000, MadeArchive::content(song, 0, song.size)));
}

void second_read_waits() {
    Game game;
    CHECK(game.open("sound/bgm/first.bin") == 0);
    const auto a = game.ask(7, {0, 0x100000, 600000, 0}), b = game.ask(7, {0, 0x200000, 1000, 0}), after = game.ask(12,
        {});
    game.run();
    CHECK(game.finished(a) == 600000 && game.finished(b) == 1000 && game.result(after) == 0);
    CHECK(game.answers_to(b)[0].cycle >= game.answers_to(a).back().cycle);
}

void pauses() {
    Game game;
    CHECK(game.open("sound/bgm/first.bin") == 0);
    const auto pause = game.ask(13, {0, 1}), read = game.ask(7, {0, 0x100000, 600000, 0});
    game.run();
    CHECK(game.result(pause) == 0);
    std::int32_t arrived = 0;
    for (const Answer& answer : game.answers_to(read)) arrived += answer.result;
    CHECK(arrived == static_cast<std::int32_t>(buffer_sectors * 2048)); // what had been read ahead
    game.ask(13, {0, 0});
    game.run();
    CHECK(game.finished(read) == 600000);
}

void cancels() {
    Game game;
    CHECK(game.open("sound/bgm/first.bin") == 0);
    game.ask(13, {0, 1});
    const auto read = game.ask(7, {0, 0x100000, 600000, 0});
    const std::uint32_t client = 0x1000 + (read - 1) % 16 * 16;
    game.run();
    CHECK(!game.answers_to(read).back().done);
    game.answers.clear();
    game.put_request(request(5, client, read, {}));
    game.run();
    CHECK(game.result(read) == 0);
    game.ask(13, {0, 0});
    const auto place = game.ask(6, {0, 0, 1});
    game.run();
    CHECK(game.result(place) == 0); // its place is lost
}

void reads_pieces() {
    Game game;
    const std::uint32_t list = game.board.heap().allocate(16);
    const std::uint8_t pieces[] = {2, 0xFD, 100, 0xFF, 1, 0x80}; // read 2, skip 3, read 100, skip 1, read 1
    std::ranges::copy(pieces, game.board.memory(list, 16).begin());
    const ArchiveFile first = file("sound/bgm/first.bin");
    CHECK(game.open(first.path, list) == 0);
    const auto id = game.ask(7, {0, 0x100000, 200 * 2048, 0});
    game.run();
    CHECK(game.finished(id) == 103 * 2048);
    CHECK(game.holds(0x100000, MadeArchive::content(first, 0, 2 * 2048)));
    CHECK(game.holds(0x100000 + 2 * 2048, MadeArchive::content(first, 5 * 2048, 100 * 2048)));
    CHECK(game.holds(0x100000 + 102 * 2048, MadeArchive::content(first, 106 * 2048, 2048)));
}

void opens_a_part() {
    Game game;
    const ArchiveFile first = file("sound/bgm/first.bin");
    CHECK(game.open(first.path, 8192, 10000) == 0);
    const auto id = game.ask(7, {0, 0x100000, 50000, 0});
    game.run();
    CHECK(game.finished(id) == 10000 - 8192);
    CHECK(game.holds(0x100000, MadeArchive::content(first, 8192, 10000 - 8192)));
}

void status_and_lists() {
    Game game;
    const auto a = game.ask(9, {0x300000, 4}, "sound/list.dat", 24), b = game.ask(9, {0, 4}, "sound/bgm", 24),
        c = game.ask(9, {0, 4}, "/nothing", 24);
    game.run();
    CHECK(game.answers_to(a)[0].status_target == 0x300000 && game.answers_to(a)[0].mode == 0x1000
        && game.answers_to(a)[0].size == 4096);
    CHECK(game.answers_to(b)[0].mode == 0x2000 && game.answers_to(c)[0].mode == 0 && game.result(c) == 0);

    const auto list = game.ask(10, {0x100000, 10, 1000, 4}, "/sound"), small = game.ask(10, {0x100000, 1, 1000, 4},
        "/sound");
    const auto tiny = game.ask(10, {0x100000, 10, 259, 4}, "/sound"), none = game.ask(10, {0x100000, 10, 1000, 4},
        "/nothing");
    game.run();
    CHECK(game.answers_to(list).size() == 4 && game.answers_to(list).back().result == 2);
    CHECK(game.result(small) == -12 && game.result(tiny) == -12 && game.result(none) == -2);
    const View memory = game.main_memory;
    CHECK(word(memory, 0x100000) == 0x1000 && word(memory, 0x100040) == 0x2000 && word(memory, 0x100048) == 4096);
    CHECK(text(memory, word(memory, 0x100080), 100) == "bgm" && text(memory, word(memory, 0x100084),
        100) == "list.dat");
}

void quick_load() {
    const auto duration = [](const ArchiveFile& item, bool quick) {
        Timing times;
        if (quick) times.quick_file = [](std::string_view name) { return name == "map.bin"; };
        Game game(times);
        const auto id = game.ask(11, {0x100000, 0, item.size, 4}, item.path);
        game.run();
        CHECK(game.finished(id) == static_cast<std::int32_t>(item.size));
        CHECK(game.holds(0x100000, MadeArchive::content(item, 0, item.size)));
        return game.answers_to(id).back().cycle;
    };
    const ArchiveFile map = file("stage/a/map.bin"), music = file("sound/bgm/first.bin");
    CHECK(duration(map, true) < duration(map, false));
    CHECK(duration(music, true) == duration(music, false));
}

void time_passes() {
    Game fast(false), slow(true);
    for (Game* game : {&fast, &slow}) {
        CHECK(game->open("sound/bgm/first.bin") == 0);
        const std::uint64_t begin = game->board.now();
        const auto id = game->ask(7, {0, 0x100000, 600000, 0});
        game->run();
        CHECK(game->finished(id) == 600000);
        const std::uint64_t needed = game->answers_to(id).back().cycle - begin;
        // The rest was there
        const std::uint64_t reading = (600000 / 2048 - buffer_sectors) * game->board.timing().sector;
        CHECK(game == &fast ? needed < 100 : needed >= reading && needed < reading + second);
    }
    CHECK(fast.order == slow.order);
}

// Somebody else has the drive for 25 ms. FILE3 asks again after 10 ms and FILE after 16, counted from the first time.
void asks_a_busy_drive_again() {
    Game game(true);
    const std::uint64_t pause = (format == Format::file ? 16 : 10) * millisecond;
    game.drive.move(25 * millisecond, 5000, [] {});
    game.ask_open("sound/bgm/first.bin");
    const std::uint64_t begin = game.board.now(), reads = begin + (25 * millisecond / pause + 1) * pause;
    game.board.run_to(reads - 1);
    CHECK(!game.drive.busy() && game.board.now() > begin + 25 * millisecond);
    game.board.run_to(reads);
    CHECK(game.drive.busy());
}

// The registers are looked at once in a picture, which is longer on a European console.
void looks_once_in_a_picture() {
    for (const std::uint64_t picture : {Timing{}.picture, second / 50}) {
        Timing times;
        times.picture = picture;
        Game game(times, false);
        game.board.run_to(picture + 5 * millisecond);
        game.tell_registers();
        CHECK(game.board.next_event() == 2 * picture);
    }
}

// Which of the two it is follows from the module that the game loads.
void the_loaded_module_decides() {
    CHECK(find_module(0xee3bacadd1acfd56, 19989)->name == "file" && find_module(0x0fae7ace4a6c7289, 21333)->name == "file3");
    CHECK(!find_module(0xee3bacadd1acfd56, 21333));
    for (const auto& [name, version, state] : {std::tuple{"file", 0x103u, 888u}, std::tuple{"file3", 0x105u, 1080u}}) {
        Disc disc;
        Processor processor(disc, timing(false));
        CHECK(message_of([&] { processor.command_with_data(request_number, {}, 0, 16); }) != ""); // nobody listens
        processor.module_started(name, "");
        const std::uint32_t values[]{MadeArchive::begin, 0, answer_number, request_number, ring_bytes, buffer_sectors, 1};
        for (std::uint32_t i = 0; i < std::size(values); ++i) processor.command(File3::set_register, words({File3::archive_sector + i, values[i]}));
        processor.run_to(processor.next_event());
        const auto connected = processor.take_events();
        CHECK(connected.size() == 2 && word(connected[0].data, 0) == File3::buffer_sectors);
        const std::uint32_t ring = word(connected[0].data, 4);
        CHECK(ring % 256 == state % 256);
        const Bytes packet = request(1, 0x1000, 1, {});
        std::ranges::copy(packet, processor.memory().begin() + ring);
        processor.command_with_data(request_number, {}, ring, static_cast<std::uint32_t>(packet.size()));
        processor.run_to(processor.next_event());
        const auto answers = processor.take_events();
        CHECK(answers.size() == 1 && word(answers[0].data, 16) == version);
    }
}

void disc_errors() {
    Game game;
    game.disc.failures = 3;
    CHECK(game.open("/readme.txt") == 0);
    const auto id = game.ask(7, {0, 0x100000, 100, 0});
    game.run();
    CHECK(game.finished(id) == 100 && game.holds(0x100000, MadeArchive::content(file("readme.txt"), 0, 100)));
    CHECK(game.disc.reads == 4);
}

void goes_around_the_ring() {
    Game game;
    for (int i = 0; i < 1000; ++i) {
        const auto id = i % 3 ? game.ask(12, {}) : game.ask(9, {0, 4}, "sound/bgm/first.bin", 24);
        if (i % 7 == 0) game.run();
        if (i % 7 == 0) CHECK(game.result(id) == 0);
    }
    game.run();
    CHECK(game.answers.size() == 1000);
}

void stops_with_a_name() {
    const auto what = [](const Bytes& packet) {
        Game game;
        return message_of([&] { game.put_request(packet); game.run(); });
    };
    constexpr std::uint32_t client = 0x1000, id = 1;
    CHECK(what(open_request(format, client, id, 0, "host0:a.bin")) == "FILE3: open outside of the archive: host0:a.bin");
    CHECK(what(load_request(client, id, {}, 0, "host0:a.bin")) == "FILE3: load from outside of the archive: host0:a.bin");
    CHECK(what(request(9, client, id, {0, 0}, "host0:a.bin", 24)) == "FILE3: status outside of the archive: host0:a.bin");
    CHECK(what(open_request(format, client, id, 4, "readme.txt")) ==
          "FILE3: \"readme.txt\" needs a slash in front; the original hangs here");
    CHECK(what(request(10, client, id, {0, 1, 1000, 0}, "host0:a")) == "FILE3: list outside of the archive: host0:a");
    // The "open" of one module makes no sense to the other: it finds no flag where it looks.
    const Format other = format == Format::file ? Format::file3 : Format::file;
    CHECK(what(open_request(other, client, id, 4, "/readme.txt")).starts_with("FILE3: open outside of the archive: "));
}

void forgotten_while_reading() {
    Game game(true);
    game.ask_open("sound/bgm/first.bin");
    game.board.run_to(game.board.now() + millisecond);
    CHECK(game.board.next_event() != ~std::uint64_t{0});
    game.file3.reset();
    game.drive.restart();
    game.run();
    CHECK(game.disc.reads == 0);
}

// ---- files of mods -------------------------------------------------------------------------------------------------

void reads_files_of_mods() {
    for (const std::uint32_t size : {1u, 2047u, 2048u, 2049u, 300000u, 900001u}) // the disc has 700,001
        for (const std::string path : {"sound/bgm/first.bin", "stage/new/map.bin"}) {
            Game game;
            const ArchiveFile of = game.disc.add(path, size, path.starts_with("sound"));
            const std::uint32_t begin = std::min(size / 2, 5000u);
            const auto status = game.ask(9, {0, 4}, "//" + path, 24);
            CHECK(game.open("/" + path) == 0);
            const auto number = game.ask(8, {0}), read = game.ask(7, {0, 0x100000, size + 5000, 0});
            game.run();
            CHECK(game.answers_to(status)[0].mode == 0x1000 && game.answers_to(status)[0].size == size);
            CHECK(game.result(number) == ae3::Outside::first_added_handle);
            CHECK(game.finished(read) == static_cast<std::int32_t>(size) && game.holds(0x100000, MadeArchive::content(of, 0, size)));
            const auto close = game.ask(4, {0}), load = game.ask(11, {0x200000, begin, size + 5000, 4}, path);
            game.run();
            CHECK(game.result(close) == 0);
            CHECK(game.finished(load) == static_cast<std::int32_t>(size - begin));
            CHECK(game.holds(0x200000, MadeArchive::content(of, begin, size - begin)));
            CHECK(game.open("sound/bgm/second.bin") == 0 && game.open("sound/bgm/third.bin") == -2); // the disc is still there, and nothing more
        }
}

void empty_files_of_mods() {
    Game game;
    game.disc.add("sound/list.dat", 0, true);
    game.disc.add("sound/nothing.dat", 0);
    for (const std::string path : {"sound/list.dat", "sound/nothing.dat"}) {
        const auto status = game.ask(9, {0, 4}, path, 24);
        CHECK(game.open(path) == 0);
        const auto read = game.ask(7, {0, 0x100000, 100, 0}), load = game.ask(11, {0x100000, 0, 100, 4}, path);
        game.run();
        CHECK(game.answers_to(status)[0].mode == 0x1000 && game.answers_to(status)[0].size == 0);
        CHECK(game.finished(read) == 0 && game.finished(load) == 0);
        const auto close = game.ask(4, {0});
        game.run();
        CHECK(game.result(close) == 0);
    }
    CHECK(game.disc.reads == 0);
}

// The same requests at the same time for files of the archive and for some of mods that lie at the same places: every answer is the same, and
// comes at the same cycle.
void files_of_mods_take_the_same_way() {
    for (const bool like_the_console : {false, true}) {
        Game disc(like_the_console), mods(like_the_console);
        const char* names[] = {"sound/bgm/first.bin", "sound/bgm/second.bin", "stage/a/map.bin", "stage/b/map.bin"};
        const char* added[] = {"sound/bgm/other.bin", "sound/new/second.bin", "stage/x/map.bin", "stage/y/map.bin"};
        for (int i = 0; i < 4; ++i) {
            const ArchiveFile at = file(names[i]);
            mods.disc.add(added[i], at.size, false, at.sector);
            CHECK(disc.open(names[i]) == i && mods.open(added[i]) == i);
        }
        std::mt19937 random(11);
        const auto below = [&](std::uint32_t end) { return static_cast<std::uint32_t>(random()) % end; };
        std::uint32_t places[4]{};
        for (int round = 0; round < 100; ++round) {
            for (std::uint32_t handle = 0; handle < 4; ++handle) {
                const std::uint32_t whole = file(names[handle]).size;
                std::uint32_t& place = places[handle];
                if (whole - place < 100) {
                    for (Game* game : {&disc, &mods}) game->ask(4, {handle});
                    CHECK(disc.open(names[handle]) == mods.open(added[handle]));
                    place = 0;
                }
                const std::uint32_t skip = below(std::min(whole - place, 8000u)), size = below(std::min(whole - place - skip, 100000u)) + 1;
                for (Game* game : {&disc, &mods}) {
                    game->ask(6, {handle, skip, 1});
                    game->ask(7, {handle, 0x100000 + handle * 0x80000, size, 0});
                }
                place += skip + size;
            }
            for (Game* game : {&disc, &mods}) game->run();
        }
        const auto same = [](const Answer& a, const Answer& b) {
            return a.request == b.request && a.client == b.client && a.id == b.id && a.result == b.result && a.done == b.done && a.cycle == b.cycle;
        };
        CHECK(std::ranges::equal(disc.answers, mods.answers, same) && disc.order == mods.order && disc.main_memory == mods.main_memory);
        CHECK(disc.disc.reads == mods.disc.reads);
    }
}

void files_of_mods_among_sixteen() {
    Game game;
    const ArchiveFile first = file("sound/bgm/first.bin"), song = game.disc.add("sound/new.bin", 123457);
    for (int i = 0; i < 16; ++i) CHECK(game.open(i % 2 ? song.path : first.path) == i);
    CHECK(game.open(song.path) == -24);
    std::vector<std::uint32_t> ids;
    for (std::uint32_t i = 0; i < 16; ++i) ids.push_back(game.ask(7, {i, 0x100000 + i * 0x20000, 0x10000 + i, 0}));
    game.run();
    for (std::uint32_t i = 0; i < 16; ++i) {
        CHECK(game.finished(ids[i]) == static_cast<std::int32_t>(0x10000 + i));
        CHECK(game.holds(0x100000 + i * 0x20000, MadeArchive::content(i % 2 ? song : first, 0, 0x10000 + i)));
    }
}

void parts_of_files_of_mods() {
    Game pieces, part;
    const ArchiveFile song = pieces.disc.add("sound/bgm/first.bin", 800000, true);
    part.disc.add(song.path, song.size, true);
    const std::uint32_t list = pieces.board.heap().allocate(16);
    const std::uint8_t numbers[] = {2, 0xFD, 100, 0xFF, 1, 0x80}; // read 2, skip 3, read 100, skip 1, read 1
    std::ranges::copy(numbers, pieces.board.memory(list, 16).begin());
    CHECK(pieces.open(song.path, list) == 0 && part.open(song.path, 8192, 10000) == 0);
    const auto a = pieces.ask(7, {0, 0x100000, 200 * 2048, 0}), b = part.ask(7, {0, 0x100000, 50000, 0});
    pieces.run();
    part.run();
    CHECK(pieces.finished(a) == 103 * 2048 && part.finished(b) == 10000 - 8192);
    CHECK(pieces.holds(0x100000 + 2 * 2048, MadeArchive::content(song, 5 * 2048, 100 * 2048)));
    CHECK(part.holds(0x100000, MadeArchive::content(song, 8192, 10000 - 8192)));
}

// What the game gets when it asks for a list: names with their sizes, "bgm/" for a directory
std::vector<std::string> list_of(Game& game, const std::string& path, std::uint32_t most = 64, std::uint32_t room = 1024) {
    const auto id = game.ask(10, {0x100000, most, room, 4}, path);
    game.run();
    const auto answers = game.answers_to(id);
    CHECK(answers.back().done == 1 && answers.back().result >= 0);
    const auto count = static_cast<std::uint32_t>(answers.back().result);
    CHECK(answers.size() == count + 2 && count <= most);
    const View memory = game.main_memory;
    std::vector<std::string> names;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t entry = 0x100000 + i * 64, name = word(memory, 0x100000 + count * 64 + i * 4);
        CHECK(name >= 0x100000 + count * 68 && name < 0x100000 + count * 64 + room);
        const bool directory = word(memory, entry) == 0x1000;
        CHECK(directory || word(memory, entry) == 0x2000);
        names.push_back(text(memory, name, room) + (directory ? "/" : " " + std::to_string(word(memory, entry + 8))));
    }
    return names;
}

void lists_files_of_mods() {
    using Names = std::vector<std::string>;
    Game game;
    game.disc.add("sound/list.dat", 5000, true); // in place of one of the disc: the list has it once, where it was
    game.disc.add("sound/a.luc", 7);
    game.disc.add("sound/b.luc", 0);
    game.disc.add("stage/new/start.luc", 9);
    CHECK((list_of(game, "/sound") == Names{"bgm/", "list.dat 4096", "a.luc 7", "b.luc 0"}));
    CHECK((list_of(game, "sound/bgm/") == Names{"first.bin 700001", "second.bin 300000"}));
    CHECK((list_of(game, "stage/a") == Names{"map.bin 65536"}));
    for (const char* path : {"stage/new", "/stage//new/"}) CHECK((list_of(game, path) == Names{"start.luc 9"}));
    const auto there = game.ask(9, {0, 4}, "stage/new", 24), none = game.ask(9, {0, 4}, "stage/old", 24);
    const auto no_list = game.ask(10, {0x100000, 64, 1024, 4}, "stage/old");
    game.run();
    CHECK(game.answers_to(there)[0].mode == 0x2000 && game.answers_to(none)[0].mode == 0 && game.result(no_list) == -2);
    CHECK(game.disc.notes.empty());
}

// It may turn out late that a file of a mod is broken, and then it counts as not there.
void a_broken_file_of_a_mod() {
    using Names = std::vector<std::string>;
    Game game;
    game.disc.add("sound/list.dat", 5000, true);
    for (const char* name : {"a", "b", "c"}) game.disc.add(std::string("sound/") + name + ".luc", 7);
    game.disc.broken = {ae3::Outside::first_added_handle, ae3::Outside::first_added_handle + 2};
    CHECK((list_of(game, "/sound") == Names{"bgm/", "list.dat 4096", "a.luc 7", "c.luc 7"}) && game.disc.notes.empty());
    CHECK(game.open("sound/b.luc") == -2);
    const auto of_the_disc = game.ask(9, {0, 4}, "sound/list.dat", 24), none = game.ask(9, {0, 4}, "sound/b.luc", 24);
    game.run();
    CHECK(game.answers_to(of_the_disc)[0].size == 4096 && game.answers_to(none)[0].mode == 0);
}

// The archive finds a directory by the first letters of its name. A new one that has just these letters is there all the same.
void a_new_directory_with_a_short_name() {
    using Names = std::vector<std::string>;
    Game game;
    CHECK((list_of(game, "sound/bg") == Names{"first.bin 700001", "second.bin 300000"})); // as in the original
    game.disc.add("sound/bgm/third.bin", 3);
    CHECK((list_of(game, "sound/bg") == Names{"first.bin 700001", "second.bin 300000", "third.bin 3"}));
    game.disc.add("sound/bg/other.bin", 4);
    CHECK((list_of(game, "sound/bg") == Names{"other.bin 4"}) && list_of(game, "sound/bgm").size() == 3);
}

// The archives of the discs have no root. The directory at 0 is "bin", and those at the top name it as the one above them, just like those that lie in it.
void directories_as_on_the_discs() {
    using Names = std::vector<std::string>;
    Game game;
    const std::uint32_t root = game.index + word(game.board.memory(game.index, 32), 24);
    std::ranges::copy(std::string_view("bin"), game.board.memory(root + 8, 4).begin());
    for (const char* path : {"stage/a/a.luc", "bin/sound/b.luc", "bin/sound/bgm/c.luc"}) game.disc.add(path, 7);
    CHECK((list_of(game, "/stage/a") == Names{"map.bin 65536", "a.luc 7"}));
    CHECK((list_of(game, "/bin/sound") == Names{"bgm/", "list.dat 4096", "b.luc 7"}));
    CHECK((list_of(game, "bin/sound/bg/") == Names{"first.bin 700001", "second.bin 300000", "c.luc 7"}));
}

// The game has room for 64 names and 1,024 bytes with them, and does not survive a refusal.
void a_list_has_room_for_so_many() {
    {
        Game game;
        for (int i = 10; i < 80; ++i) game.disc.add("sound/bgm/" + std::to_string(i), 1);
        const auto names = list_of(game, "sound/bgm");
        CHECK(names.size() == 64 && names[0] == "first.bin 700001" && names[2] == "10 1" && names[63] == "71 1");
        CHECK(game.disc.notes.size() == 1);
        CHECK(game.disc.notes[0].starts_with("The game has room for 64 names in its list of sound/bgm, and for 1024 bytes"));
        CHECK(game.disc.notes[0].ends_with("not in it: 72, 73, 74, 75, 76, 77, 78, 79"));
    }
    Game game;
    const std::string long_name(300, 'x');
    for (int i = 0; i < 30; ++i) game.disc.add("sound/bgm/" + long_name + std::to_string(i), 1);
    game.disc.add("sound/bgm/z", 1);
    // 2 names of the disc with 14 and 15 bytes, 3 with 305, and the short one that still fits behind them
    const auto names = list_of(game, "sound/bgm");
    CHECK(names.size() == 6 && names[4] == long_name + "2 1" && names[5] == "z 1");
    CHECK(game.disc.notes.size() == 1 && game.disc.notes[0].ends_with(" and 7 more"));
    // Exactly as much as there is room for, and one byte less
    Game exact;
    exact.disc.add("sound/bgm/" + std::string(260 - 14 - 15 - 5, 'y'), 1);
    CHECK(list_of(exact, "sound/bgm", 64, 260).size() == 3 && exact.disc.notes.empty());
    exact.disc.add("sound/bgm/2", 1);
    CHECK(list_of(exact, "sound/bgm", 64, 261).size() == 3 && exact.disc.notes.size() == 1);
    // What the archive alone has is refused as ever, whatever a mod adds.
    const auto id = exact.ask(10, {0x100000, 1, 1024, 4}, "sound/bgm");
    exact.run();
    CHECK(exact.result(id) == -12);
}

void quick_load_of_a_mod() {
    Timing times;
    static std::string asked;
    asked.clear();
    times.quick_file = [](std::string_view name) { asked += std::string(name) + ' '; return false; };
    Game game(times);
    game.disc.add("stage/a/map.bin", 5000, true);
    game.disc.add("stage/new/bank.hd", 5000);
    for (const char* path : {"stage/a/map.bin", "stage/new/bank.hd"}) game.ask(11, {0x100000, 0, 5000, 4}, path);
    game.run();
    CHECK(asked == "map.bin bank.hd "); // the name alone, as for a file of the archive
}

void a_file_of_a_mod_that_is_gone() {
    Game game;
    game.disc.add("sound/bgm/first.bin", 900000, true);
    CHECK(game.open("sound/bgm/first.bin") == 0);
    game.disc.forget();
    CHECK(message_of([&] { game.ask(7, {0, 0x100000, 600000, 0}); game.run(); }) == "FILE3: a file of a mod is not there any more");
}

// ---- the directory of a disc ---------------------------------------------------------------------------------------

class Image final : public Disc {
public:
    std::vector<std::uint8_t> sectors = std::vector<std::uint8_t>(40 * 2048);
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        if ((sector + count) * std::size_t{2048} > sectors.size()) return false;
        std::copy_n(sectors.begin() + sector * 2048, count * 2048, to);
        return true;
    }
    std::size_t record(std::size_t at, const std::string& name, std::uint32_t first, std::uint32_t size,
        bool directory) {
        const std::size_t length = (33 + name.size() + 1) & ~std::size_t{1};
        sectors[at] = static_cast<std::uint8_t>(length);
        put(sectors, at + 2, first);
        put(sectors, at + 10, size);
        sectors[at + 25] = directory ? 2 : 0;
        sectors[at + 32] = static_cast<std::uint8_t>(name.size());
        std::ranges::copy(name, sectors.begin() + static_cast<std::ptrdiff_t>(at + 33));
        return at + length;
    }
    Image() {
        const std::string itself(1, '\0'), above(1, '\1');
        sectors[16 * 2048] = 1;
        std::memcpy(&sectors[16 * 2048 + 1], "CD001", 5);
        record(16 * 2048 + 156, itself, 20, 4096, true);
        std::size_t at = record(record(20 * 2048, itself, 20, 4096, true), above, 20, 4096, true);
        at = record(at, "DATA.BIN;1", 1000, 123456, false);
        record(at, "README.;1", 900, 5, false);
        record(21 * 2048, "MODULES", 22, 2048, true); // in the second sector of the root
        at = record(record(22 * 2048, itself, 22, 2048, true), above, 20, 4096, true);
        record(at, "FILE3.IRX;1", 800, 21000, false);
    }
};

void finds_files_on_a_disc() {
    Image image;
    const IsoDirectory iso(image);
    for (const char* path : {"\\DATA.BIN;1", "DATA.BIN", "cdrom0:\\data.bin;1", "/Data.Bin"}) {
        const auto found = iso.find(path);
        CHECK(found && found->first == 1000 && found->size == 123456 && !found->directory);
    }
    CHECK(iso.find("\\MODULES\\FILE3.IRX;1")->first == 800);
    CHECK(iso.find("modules//file3.irx")->size == 21000);
    CHECK(iso.find("readme")->first == 900 && iso.find("README.")->first == 900);
    CHECK(iso.find("modules")->directory && iso.find("")->first == 20);
    for (const char* path : {"DATA.BIN;2", "DATA", "DATA.BIN\\X", "MODULES\\DATA.BIN",
        "FILE3.IRX"}) CHECK(!iso.find(path));
    CHECK(iso.list(*iso.root()).size() == 3);
    image.sectors[16 * 2048 + 1] = 0;
    CHECK(!iso.root() && !iso.find("DATA.BIN"));
}

// A module that is loaded by its name comes through the same drive.
void a_file_by_its_name_waits_for_the_drive() {
    Image image;
    std::size_t at = image.record(22 * 2048, std::string(1, '\0'), 22, 2048, true);
    at = image.record(at, std::string(1, '\1'), 20, 4096, true);
    image.record(at, "TEST.BIN;1", 30, 5000, false);
    for (std::size_t i = 0; i < 5000; ++i) image.sectors[30 * 2048 + i] = static_cast<std::uint8_t>(i * 7 + i / 256);
    ClockBoard board(image, timing(true));
    Drive drive(board);
    std::string order;
    drive.move(millisecond, 5000, [&order] { order += 'm'; });
    read_device_file(board, drive, "cdrom0:\\MODULES\\TEST.BIN;1", [&](const std::optional<Bytes>& file) {
        CHECK(file && file->size() == 5000 && std::equal(file->begin(), file->end(), &image.sectors[30 * 2048]));
        order += 'f';
    });
    read_device_file(board, drive, "cdrom0:\\DATA.BIN;1", [&](const std::optional<Bytes>& file) {
        CHECK(!file); // its sectors are not in this image
        order += 'n';
    });
    while (board.next_event() != ~std::uint64_t{0}) board.run_to(board.next_event());
    CHECK(order == "mfn" && drive.head() > 33);
    CHECK(board.now() > millisecond + timing(true).disc_read(5000, 30, 3));
}

struct Test {
    const char* name;
    void (*run)();
    std::initializer_list<Format> about;
};
constexpr auto newer = {Format::file3}, earlier = {Format::file}, both = {Format::file3, Format::file};
const Test all_tests[] = {
    {"the two sides find each other", connects, both},
    {"the registers are looked at once in a picture", looks_once_in_a_picture, both},
    {"the loaded module decides", the_loaded_module_decides, newer},
    {"no memory for the buffer", no_memory, both},
    {"version", version, both},
    {"a file is read to its end", reads_a_file, both},
    {"errors", errors, both},
    {"sixteen files at once", sixteen_files, both},
    {"any size, several files", any_size, both},
    {"seek", seeks, both},
    {"load closes the file", loads_and_closes, both},
    {"load into the second processor's memory", into_the_second_memory, newer},
    {"load knows only the main memory", earlier_load_goes_to_the_main_memory, earlier},
    {"read into the second processor's memory", reads_into_the_second_memory, both},
    {"a second read waits for the first", second_read_waits, both},
    {"pause", pauses, both},
    {"cancel", cancels, both},
    {"list of pieces", reads_pieces, newer},
    {"a part of a file", opens_a_part, newer},
    {"open takes the whole file", earlier_open_takes_the_whole_file, earlier},
    {"status and lists", status_and_lists, both},
    {"only the chosen file loads sooner", quick_load, both},
    {"time changes no order", time_passes, both},
    {"a busy drive is asked again", asks_a_busy_drive_again, both},
    {"errors of the disc", disc_errors, both},
    {"around the ring", goes_around_the_ring, both},
    {"what is not there stops with a name", stops_with_a_name, both},
    {"forgotten while the drive reads", forgotten_while_reading, both},
    {"files of mods are read", reads_files_of_mods, both},
    {"empty files of mods", empty_files_of_mods, both},
    {"files of mods take the same way", files_of_mods_take_the_same_way, both},
    {"files of mods among sixteen", files_of_mods_among_sixteen, both},
    {"parts of files of mods", parts_of_files_of_mods, newer},
    {"files of mods are in the list of their directory", lists_files_of_mods, both},
    {"a broken file of a mod counts as not there", a_broken_file_of_a_mod, both},
    {"a new directory with a short name", a_new_directory_with_a_short_name, both},
    {"directories as on the discs", directories_as_on_the_discs, both},
    {"a list has room for so many", a_list_has_room_for_so_many, both},
    {"the chosen files of a mod load sooner", quick_load_of_a_mod, both},
    {"a file of a mod that is gone", a_file_of_a_mod_that_is_gone, both},
    {"ISO 9660 directory", finds_files_on_a_disc, newer},
    {"a file by its name waits for the drive", a_file_by_its_name_waits_for_the_drive, newer},
};

} // namespace

int main() {
    int done = 0, failed = 0;
    for (const Test& test : all_tests)
        for (const Format about : test.about) {
            format = about;
            ++done;
            try {
                test.run();
            } catch (const std::exception& e) {
                ++failed;
                std::printf("FAILED %s, %s: %s\n", about == Format::file ? "FILE" : "FILE3", test.name, e.what());
            }
        }
    std::printf("%d tests, %d failed\n", done, failed);
    return failed != 0;
}
