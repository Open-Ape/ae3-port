// The one drive below the disc service and FILE3: what each of them does while the other one reads.
#include "board.h"
#include "check.h"
#include "disc.h"
#include "drive.h"
#include "file3.h"
#include "file3_archive.h"
#include "processor.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace services;
using tests::ArchiveFile;
using tests::MadeArchive;
using tests::request;
using Event = ClockBoard::Event;

constexpr std::uint32_t ring_bytes = 0x2000, buffer_sectors = 128, answers = 1, requests = 1;
constexpr std::uint32_t edges_at = 0x9000, progress_at = 0xA000, found_at = 0xB000, disc_data_at = 0x10000,
                        file_data_at = 0x200000;
constexpr std::uint32_t disc_sector = 100; // in front of the archive

class Outside final : public ae3::Outside {
public:
    std::vector<std::pair<std::uint32_t, std::uint32_t>> reads;
    std::uint32_t begun = 0, begun_end = 0; // the read that the drive has said last
    std::uint32_t failures = 0;
    std::uint32_t disc_sectors() override { return 1u << 20; }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        reads.emplace_back(sector, count);
        CHECK(sector >= begun && sector + count <= begun_end);
        if (failures) return --failures, false;
        MadeArchive::read(sector, count, to);
        return true;
    }
    void disc_read_begins(std::uint32_t sector, std::uint32_t count) override { begun = sector, begun_end = sector + count; }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2006, 1, 1, 0, 0, 0}; }
    std::string card_folder(unsigned) override { return {}; }
};

const MadeArchive& archive() {
    static const MadeArchive made({{"big.bin", 0, 700001}, {"small.bin", 0, 5000}});
    return made;
}

struct Console {
    explicit Console(bool like_the_console = true) : board(outside, timing(like_the_console)) {
        const auto size = static_cast<std::uint32_t>(archive().index().size());
        index = board.heap().allocate(size);
        std::ranges::copy(archive().index(), board.memory(index, size).begin());
        const std::uint32_t registers[]{MadeArchive::begin, index, answers, requests, ring_bytes, buffer_sectors, 1};
        for (std::uint32_t i = 0; i < std::size(registers); ++i)
            CHECK(file3->command(File3::set_register, words({File3::archive_sector + i, registers[i]}), 0, 0));
        for (const Event& event : finish())
            if (word(event.data, 0) == File3::buffer_sectors) ring = word(event.data, 4);
        CHECK(ring != 0);
    }
    static Timing timing(bool like_the_console) {
        Timing result;
        result.like_the_console = like_the_console;
        return result;
    }
    std::uint32_t call(std::uint32_t server, std::uint32_t function, const Bytes& sent = {}, std::uint32_t size = 4) {
        board.expect(++calls, size);
        disc.call(server, function, sent, size, calls);
        return calls;
    }
    // Loads a whole file. Its answers carry the number that comes back.
    std::uint32_t load(const char* path, std::uint32_t to = file_data_at) {
        const auto& files = archive().files();
        const auto file = std::ranges::find(files, std::string(path), &ArchiveFile::path);
        const Bytes packet = request(11, 0x1000, ++loads, {to, 0, file->size, 4}, std::string("/") + path);
        const std::uint32_t at = ring + place, size = static_cast<std::uint32_t>(packet.size());
        CHECK(place + size <= ring_bytes);
        std::ranges::copy(packet, board.memory(at, size).begin());
        place += size;
        CHECK(file3->command(requests, {}, at, size));
        return loads;
    }
    void keep() {
        for (Event& event : board.take_events()) events.push_back(std::move(event));
    }
    // Until nothing is left to do. Whoever polls for ever fails here.
    std::vector<Event> finish() {
        for (int i = 0; board.next_event() != ~std::uint64_t{0}; ++i) {
            CHECK(i < 100000);
            board.run_to(board.next_event());
        }
        keep();
        CHECK(!drive.busy());
        return std::exchange(events, {});
    }
    void run_until_busy(bool busy) {
        while (drive.busy() != busy) {
            CHECK(board.next_event() != ~std::uint64_t{0});
            board.run_to(board.next_event());
        }
    }

    Outside outside;
    ClockBoard board;
    Drive drive{board};
    Disc disc{board, drive};
    std::unique_ptr<File3> file3 = std::make_unique<File3>(board, drive, "");
    std::uint32_t index = 0, ring = 0, place = 0, calls = 0, loads = 0;
    std::vector<Event> events;
};

Bytes read_request(std::uint32_t sector, std::uint32_t count, std::uint32_t to = disc_data_at) {
    return words({sector, count, to, 0x100, edges_at, progress_at});
}

const Event& answer_to(const std::vector<Event>& events, std::uint32_t number) {
    const auto found = std::ranges::find_if(events, [number](const Event& event) {
        return event.kind == Event::Kind::answer && event.number == number;
    });
    CHECK(found != events.end());
    return *found;
}
// The last answer of FILE3 to a load.
const Event& end_of_load(const std::vector<Event>& events, std::uint32_t id) {
    const auto found = std::ranges::find_if(events, [id](const Event& event) {
        return event.kind == Event::Kind::command && word(event.data, 12) == id && word(event.data, 24) == 1;
    });
    CHECK(found != events.end());
    return *found;
}
Bytes main_memory(const std::vector<Event>& events) {
    Bytes memory(4u << 20);
    for (const Event& event : events)
        if (event.kind == Event::Kind::copy) std::ranges::copy(event.data, memory.begin() + event.address);
    return memory;
}
void check_file(const Bytes& memory, const char* path, std::uint32_t at = file_data_at) {
    const auto& files = archive().files();
    const ArchiveFile file = *std::ranges::find(files, std::string(path), &ArchiveFile::path);
    const Bytes content = MadeArchive::content(file, 0, file.size);
    CHECK(std::equal(content.begin(), content.end(), memory.begin() + at));
}
void check_sectors(const Bytes& memory, std::uint32_t sector, std::uint32_t count) {
    Bytes data(std::size_t{count} * sector_size);
    MadeArchive::read(sector, count, data.data());
    CHECK(std::equal(data.begin(), data.end(), memory.begin() + disc_data_at));
}

void file3_waits_for_the_disc_service() {
    Console console;
    const std::uint64_t begin = console.board.now();
    const auto call = console.call(Disc::drive_server, 1, read_request(disc_sector, 200), 0);
    const auto id = console.load("small.bin");
    const auto events = console.finish();
    const auto &read = answer_to(events, call), &load = end_of_load(events, id);
    CHECK(read.cycle < load.cycle);
    // FILE3 looks every 10 ms, counted from the first time that it was refused.
    const std::uint64_t pause = 10 * millisecond, look = begin + (read.cycle - begin + pause - 1) / pause * pause;
    const ArchiveFile& small = archive().files()[1];
    CHECK(small.path == "small.bin");
    CHECK(load.cycle == look + Timing{}.disc_read(disc_sector + 200, MadeArchive::begin + small.sector, 3));
    // Each of the reads is whole; none begins in the middle of another one.
    const auto first_of_file3 = std::ranges::find_if(console.outside.reads, [](const auto& r) {
        return r.first >= MadeArchive::begin;
    });
    CHECK(std::all_of(console.outside.reads.begin(), first_of_file3, [](const auto& r) { return r.first < 400; }));
    CHECK(std::all_of(first_of_file3, console.outside.reads.end(), [](const auto& r) { return r.first >= 400; }));
    const Bytes memory = main_memory(events);
    check_sectors(memory, disc_sector, 200);
    check_file(memory, "small.bin");
}

void file3_waits_for_every_command() {
    for (const std::uint32_t function : {5u, 6u, 7u, 8u, 13u}) {
        Console console;
        const std::uint32_t target = console.board.heap().allocate(64 * sector_size);
        const auto call = console.call(Disc::drive_server, function,
                                       function == 13 ? read_request(disc_sector, 64, target) : words({5000}));
        const auto id = console.load("small.bin");
        const auto events = console.finish();
        CHECK(end_of_load(events, id).cycle > console.board.timing().rotation_wait);
        if (function != 13) CHECK(word(answer_to(events, call).data, 0) == 1);
        if (function != 13) CHECK(answer_to(events, call).cycle < end_of_load(events, id).cycle);
        check_file(main_memory(events), "small.bin");
    }
}

void disc_service_is_refused() {
    // Ready questions and the error, in the middle of a read of FILE3.
    Console console;
    const auto load = [&console] {
        const auto id = console.load("big.bin");
        console.run_until_busy(true);
        console.board.run_to(console.board.now() + millisecond);
        CHECK(console.drive.busy());
        return id;
    };
    auto id = load();
    const auto now = console.board.now();
    const auto ready = console.call(Disc::drive_server, 14), state = console.call(Disc::ready_server, 0, words({1}));
    const auto error = console.call(Disc::control_server, 4), wait = console.call(Disc::ready_server, 0, words({0}));
    console.keep();
    CHECK(answer_to(console.events, ready).cycle == now && word(answer_to(console.events, ready).data, 0) == 6);
    CHECK(word(answer_to(console.events, state).data, 0) == 6 && word(answer_to(console.events, error).data, 0) == 0);
    auto events = console.finish();
    CHECK(word(answer_to(events, wait).data, 0) == 2 && answer_to(events, wait).cycle > now);
    check_file(main_memory(events), "big.bin");
    (void)end_of_load(events, id);

    // A read at a line: refused at once, nothing arrives. FILE3's own end clears the error again.
    id = load();
    console.keep();
    console.events.clear();
    auto call = console.call(Disc::drive_server, 1, read_request(disc_sector, 3), 4);
    CHECK(console.drive.error() == Drive::read_failed);
    console.keep();
    CHECK(word(answer_to(console.events, call).data, 0) == 0);
    CHECK(console.events.size() == 3); // the ends, how far, the answer
    events = console.finish();
    CHECK(console.drive.error() == Drive::no_error);
    (void)end_of_load(events, id);

    // Between two lines: it waits for the end of FILE3's read and fails then.
    id = load();
    const auto before = console.board.now();
    call = console.call(Disc::drive_server, 1, read_request(disc_sector, 3, disc_data_at + 5), 4);
    events = console.finish();
    CHECK(answer_to(events, call).cycle > before && word(answer_to(events, call).data, 0) == 0);

    // Into second memory: tells how far the other read is, every 8 ms, and starts nothing.
    id = load();
    console.keep();
    console.events.clear();
    const auto reads = console.outside.reads.size();
    const std::uint32_t target = console.board.heap().allocate(3 * sector_size);
    const auto from = console.board.now();
    call = console.call(Disc::drive_server, 13, read_request(disc_sector, 3, target), 0);
    events = console.finish();
    const auto& answer = answer_to(events, call);
    CHECK(answer.cycle > from && (answer.cycle - from) % (8 * millisecond) == 0);
    std::uint32_t told = 0;
    for (const Event& event : events) told += event.kind == Event::Kind::copy && event.address == progress_at;
    CHECK(told == (answer.cycle - from) / (8 * millisecond));
    CHECK(std::all_of(console.outside.reads.begin() + static_cast<std::ptrdiff_t>(reads), console.outside.reads.end(),
                      [](const auto& r) { return r.first >= MadeArchive::begin; }));

    // The other commands: the answer 0, when the drive is free.
    for (const std::uint32_t function : {5u, 6u, 7u, 8u}) {
        (void)load();
        const auto asked = console.board.now();
        call = console.call(Disc::drive_server, function, words({7}));
        events = console.finish();
        CHECK(word(answer_to(events, call).data, 0) == 0 && answer_to(events, call).cycle > asked);
        CHECK(console.drive.head() >= MadeArchive::begin && !console.drive.stopped());
    }

    // A search finds nothing, at once.
    (void)load();
    Bytes search(300);
    std::ranges::copy(std::string("\\DATA.BIN;1"), search.begin() + 36);
    put(std::span(search), 292, found_at);
    const auto asked = console.board.now();
    call = console.call(Disc::search_server, 0, search);
    events = console.finish();
    CHECK(word(answer_to(events, call).data, 0) == 0 && answer_to(events, call).cycle == asked);
}

void media_counts_for_both() {
    Console console;
    CHECK(console.call(Disc::control_server, 0x22, words({1})) == 1); // a CD, please
    const auto id = console.load("small.bin");
    console.events = console.finish();
    CHECK(console.outside.reads.empty()); // and nobody polls
    CHECK(console.board.next_event() == ~std::uint64_t{0});
    (void)console.call(Disc::control_server, 0x22, words({2}));
    const auto events = console.finish();
    (void)end_of_load(events, id);
    check_file(main_memory(events), "small.bin");
}

void one_error_for_both() {
    Console console;
    console.outside.failures = 1;
    const auto id = console.load("small.bin");
    console.run_until_busy(true);
    console.run_until_busy(false);
    CHECK(console.drive.error() == Drive::read_error); // sceCdGetError tells what happened to FILE3
    const auto error = console.call(Disc::control_server, 4);
    const auto events = console.finish();
    CHECK(word(answer_to(events, error).data, 0) == 0x30 && console.drive.error() == Drive::no_error);
    (void)end_of_load(events, id);
    check_file(main_memory(events), "small.bin");
}

void waits_in_order() {
    Console console(false);
    std::string order;
    console.drive.move(100, 5, [&] {
        order += 'a';
        console.drive.move(100, 6, [&] { order += 'b'; });
    });
    console.drive.when_idle([&] { order += 'c'; });
    console.drive.when_idle([&] {
        order += 'd';
        console.drive.move(100, 7, [&] { order += 'e'; });
    });
    console.drive.when_idle([&] { order += 'f'; });
    (void)console.finish();
    CHECK(order == "abcdef" && console.drive.head() == 7);
}

// Any mixture gives the same data as one after the other, and twice the same events.
void same_data_as_one_after_the_other() {
    for (unsigned seed = 1; seed <= 60; ++seed) {
        std::vector<Event> runs[2];
        for (auto& run : runs) {
            std::mt19937 random(seed);
            Console console(seed % 3 != 0);
            const std::uint32_t count = 1 + static_cast<std::uint32_t>(random() % 150);
            const std::uint64_t later = random() % (60 * millisecond);
            const bool file3_first = random() % 2 != 0;
            std::uint32_t id = 0, call = 0;
            if (file3_first) id = console.load("big.bin");
            else call = console.call(Disc::drive_server, 1, read_request(disc_sector, count), 4);
            console.board.run_to(console.board.now() + later);
            if (file3_first) {
                // As the main processor's library does: it asks and comes back as long as the drive is not ready.
                for (;;) {
                    const auto ready = console.call(Disc::drive_server, 14);
                    console.keep();
                    if (word(answer_to(console.events, ready).data, 0) == 2) break;
                    console.board.run_to(console.board.now() + millisecond);
                }
                call = console.call(Disc::drive_server, 1, read_request(disc_sector, count), 4);
            } else {
                id = console.load("big.bin");
            }
            run = console.finish();
            CHECK(word(answer_to(run, call).data, 0) == count * sector_size);
            (void)end_of_load(run, id);
            const Bytes memory = main_memory(run);
            check_sectors(memory, disc_sector, count);
            check_file(memory, "big.bin");
        }
        CHECK(runs[0].size() == runs[1].size());
        for (std::size_t i = 0; i < runs[0].size(); ++i) {
            const Event &a = runs[0][i], &b = runs[1][i];
            CHECK(a.kind == b.kind && a.cycle == b.cycle && a.number == b.number && a.address == b.address && a.data == b.data);
        }
    }
}

void restart_in_the_middle() {
    Outside outside;
    Processor processor(outside);
    const auto finish = [&processor] {
        for (int i = 0; processor.next_event() != ~std::uint64_t{0}; ++i) {
            CHECK(i < 100000);
            processor.run_to(processor.next_event());
        }
        return processor.take_events();
    };
    (void)finish();
    (void)processor.call(Disc::drive_server, 1, read_request(disc_sector, 100), 0);
    (void)processor.call(Disc::ready_server, 0, words({0}), 4); // waits
    processor.run_to(processor.board().now() + 100 * millisecond);
    processor.restart("");
    (void)processor.take_events();
    const auto reads = outside.reads.size();
    CHECK(finish().empty() && outside.reads.size() == reads);
    // The drive is free and works.
    const auto ready = processor.call(Disc::drive_server, 14, {}, 4);
    const auto read = processor.call(Disc::drive_server, 1, read_request(disc_sector, 5), 4);
    const auto events = finish();
    CHECK(word(answer_to(events, ready).data, 0) == 2 && word(answer_to(events, read).data, 0) == 5 * sector_size);
    check_sectors(main_memory(events), disc_sector, 5);
}

void restart_while_file3_waits() {
    Console console;
    (void)console.call(Disc::drive_server, 1, read_request(disc_sector, 100), 0);
    (void)console.load("small.bin");
    console.board.run_to(console.board.now() + 30 * millisecond);
    console.file3.reset();
    console.drive.restart();
    const auto reads = console.outside.reads.size();
    (void)console.finish();
    CHECK(console.outside.reads.size() == reads);
}

} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[]{
        {"FILE3 waits for the disc service", file3_waits_for_the_disc_service},
        {"FILE3 waits for every command", file3_waits_for_every_command},
        {"the disc service is refused", disc_service_is_refused},
        {"the kind of disc counts for both", media_counts_for_both},
        {"one error for both", one_error_for_both},
        {"waits in order", waits_in_order},
        {"same data as one after the other", same_data_as_one_after_the_other},
        {"restart in the middle", restart_in_the_middle},
        {"restart while FILE3 waits", restart_while_file3_waits},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& e) {
            std::printf("%s: %s\n", name, e.what());
            ++failed;
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed ? 1 : 0;
}
