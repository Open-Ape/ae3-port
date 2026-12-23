// FILE3 and the ISO 9660 directory without anything from the game's disc: the test makes its own archive and its own
// image.
#include "board.h"
#include "check.h"
#include "device_file.h"
#include "file3.h"
#include "file3_archive.h"
#include "iso.h"

#include <cstdio>
#include <functional>
#include <random>
#include <utility>

namespace {

using namespace services;
using tests::ArchiveFile;
using tests::MadeArchive;
using tests::request;

constexpr std::uint32_t ring_bytes = 0x2000, buffer_sectors = 128, answer_number = 1, request_number = 1;

class Disc : public ae3::Outside {
public:
    std::uint32_t failures = 0, reads = 0;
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
        : board(disc, timing(like_the_console)), drive(board), file3(std::make_unique<File3>(board, drive, "")),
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
        const auto id = ask(3, {1, 0x1FFu | 4u << 16, from, end}, path);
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
    CHECK(game.ring % 256 == 1080 % 256); // the original's own state lies in front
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
    CHECK(game.result(id) == 0x105);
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
    const auto id = game.ask(11, {target, 0, map.size, 4 | 1u << 16}, map.path);
    game.order.clear();
    game.run();
    CHECK(game.finished(id) == static_cast<std::int32_t>(map.size));
    CHECK(game.order.find('d') == std::string::npos);
    CHECK(std::ranges::equal(game.board.memory(target, map.size), MadeArchive::content(map, 0, map.size)));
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
    const auto what = [](std::uint32_t number, std::initializer_list<std::uint32_t> values, const char* path,
        std::size_t at = 32) {
        Game game;
        return message_of([&] { game.ask(number, values, path, at); game.run(); });
    };
    CHECK(what(3, {1, 0x1FF, 0, 0}, "host0:a.bin") == "FILE3: open outside of the archive: host0:a.bin");
    CHECK(what(11, {0, 0, 0, 0}, "host0:a.bin") == "FILE3: load from outside of the archive: host0:a.bin");
    CHECK(what(9, {0, 0}, "host0:a.bin", 24) == "FILE3: status outside of the archive: host0:a.bin");
    CHECK(what(3, {1, 4u << 16, 0, 0},
        "readme.txt") == "FILE3: \"readme.txt\" needs a slash in front; the original hangs here");
    CHECK(what(10, {0, 1, 1000, 0}, "host0:a") == "FILE3: list outside of the archive: host0:a");
}

void forgotten_while_reading() {
    Game game(true);
    game.ask(3, {1, 0x1FFu | 4u << 16, 0, 0}, "sound/bgm/first.bin");
    game.board.run_to(game.board.now() + millisecond);
    CHECK(game.board.next_event() != ~std::uint64_t{0});
    game.file3.reset();
    game.drive.restart();
    game.run();
    CHECK(game.disc.reads == 0);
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

} // namespace

int main() {
    const std::pair<const char*, std::function<void()>> tests[] = {
        {"the two sides find each other", connects},
        {"no memory for the buffer", no_memory},
        {"version", version},
        {"a file is read to its end", reads_a_file},
        {"errors", errors},
        {"sixteen files at once", sixteen_files},
        {"any size, several files", any_size},
        {"seek", seeks},
        {"load closes the file", loads_and_closes},
        {"load into the second processor's memory", into_the_second_memory},
        {"a second read waits for the first", second_read_waits},
        {"pause", pauses},
        {"cancel", cancels},
        {"list of pieces", reads_pieces},
        {"a part of a file", opens_a_part},
        {"status and lists", status_and_lists},
        {"time changes no order", time_passes},
        {"errors of the disc", disc_errors},
        {"around the ring", goes_around_the_ring},
        {"what is not there stops with a name", stops_with_a_name},
        {"forgotten while the drive reads", forgotten_while_reading},
        {"ISO 9660 directory", finds_files_on_a_disc},
        {"a file by its name waits for the drive", a_file_by_its_name_waits_for_the_drive},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& e) {
            ++failed;
            std::printf("FAILED %s: %s\n", name, e.what());
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed != 0;
}
