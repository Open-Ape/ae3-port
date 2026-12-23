// The disc service with a disc that this file makes up.
#include "board.h"
#include "check.h"
#include "disc.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using services::Bytes;
using services::ClockBoard;
using services::Disc;
using services::millisecond;
using services::sector_size;
using services::Timing;
using services::View;
using services::word;
using services::words;
using Kind = ClockBoard::Event::Kind;

constexpr std::uint32_t edges_at = 0x9000, progress_at = 0xA000, found_at = 0xB000, main_at = 0x10000;

class Outside final : public ae3::Outside {
public:
    static constexpr std::uint32_t sectors = 4000, first_file = 500, file_size = 5000;

    Outside() {
        Bytes volume(sector_size), directories(sector_size), root(sector_size);
        volume[0] = 1;
        std::ranges::copy(std::string("CD001"), volume.begin() + 1);
        directories[0] = 1; // one directory, the root: its name is a zero
        services::put(std::span(directories), 2, std::uint32_t{260});
        directories[6] = 1;
        std::size_t at = 0;
        for (const std::string& name : {std::string(1, '\0'), std::string(1, '\1'), std::string("DATA.BIN;1")}) {
            const std::size_t size = 34 + name.size() - name.size() % 2;
            root[at] = static_cast<std::uint8_t>(size);
            services::put(std::span(root), at + 2, name.size() > 1 ? first_file : 260);
            services::put(std::span(root), at + 10, name.size() > 1 ? file_size : sector_size);
            const std::uint8_t date[]{105, 7, 14, 12, 34, 56};
            std::ranges::copy(date, root.begin() + static_cast<std::ptrdiff_t>(at) + 18);
            root[at + 25] = name.size() > 1 ? 0 : 2;
            root[at + 32] = static_cast<std::uint8_t>(name.size());
            std::ranges::copy(name, root.begin() + static_cast<std::ptrdiff_t>(at) + 33);
            at += size;
        }
        known_ = {{16, volume}, {257, directories}, {260, root}};
    }

    static std::uint8_t byte(std::uint32_t sector, std::uint32_t at) {
        return static_cast<std::uint8_t>(sector * 37 + at * 11 + at / 256);
    }
    std::uint32_t disc_sectors() override { return sectors; }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        ++reads;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (sector + i >= sectors || bad.contains(sector + i)) return false;
            const auto known = known_.find(sector + i);
            for (std::uint32_t k = 0; k < sector_size; ++k)
                *to++ = known != known_.end() ? known->second[k] : byte(sector + i, k);
        }
        return true;
    }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2005, 7, 14, 23, 59, 8}; }
    std::string card_folder(unsigned) override { return {}; }

    std::set<std::uint32_t> bad;
    int reads = 0;

private:
    std::map<std::uint32_t, Bytes> known_;
};

struct Console {
    explicit Console(bool like_the_console = true) : board(outside, timing(like_the_console)), drive(board), disc(board, drive) {}
    static Timing timing(bool like_the_console) {
        Timing result;
        result.like_the_console = like_the_console;
        return result;
    }
    std::uint32_t call(std::uint32_t server, std::uint32_t function, const Bytes& sent = {}, std::uint32_t size = 4) {
        board.expect(++number, size);
        disc.call(server, function, sent, size, number);
        return number;
    }
    std::vector<ClockBoard::Event> finish() {
        while (board.next_event() != ~std::uint64_t{0}) board.run_to(board.next_event());
        return board.take_events();
    }
    // Until everything is done; the answer of the last event.
    Bytes ask(std::uint32_t server, std::uint32_t function, const Bytes& sent = {}, std::uint32_t size = 4) {
        call(server, function, sent, size);
        const auto events = finish();
        CHECK(!events.empty() && events.back().kind == Kind::answer && events.back().number == number);
        return events.back().data;
    }
    std::uint32_t error() { return word(ask(Disc::control_server, 4), 0); }

    Outside outside;
    ClockBoard board;
    services::Drive drive;
    Disc disc;
    std::uint32_t number = 0;
};

Bytes read_request(std::uint32_t sector, std::uint32_t count, std::uint32_t to, std::uint32_t mode = 0x100) {
    return words({sector, count, to, mode, edges_at, progress_at});
}

// The main memory with what _sceCd_cd_read_intr of the main processor's library does at the end of a read.
Bytes main_memory(const std::vector<ClockBoard::Event>& events) {
    Bytes memory(1 << 20, 0xEE);
    for (const auto& event : events) {
        if (event.kind != Kind::copy) continue;
        CHECK(event.address + event.data.size() <= memory.size());
        std::ranges::copy(event.data, memory.begin() + event.address);
    }
    const View edges = View(memory).subspan(edges_at, 144);
    const Bytes head(edges.begin() + 16, edges.begin() + 80), tail(edges.begin() + 80, edges.end());
    std::copy_n(head.begin(), word(edges, 0), memory.begin() + word(edges, 8));
    std::copy_n(tail.begin(), word(edges, 4), memory.begin() + word(edges, 12));
    return memory;
}

void check_read(const Bytes& memory, std::uint32_t sector, std::uint32_t count, std::uint32_t to) {
    for (std::uint32_t i = 0; i < count * sector_size; ++i)
        CHECK(memory[to + i] == Outside::byte(sector + i / sector_size, i % sector_size));
    CHECK(memory[to - 1] == 0xEE && memory[to + count * sector_size] == 0xEE);
}

bool stops_with(const std::string& text, const std::function<void()>& what) {
    try {
        what();
    } catch (const std::runtime_error& e) {
        return std::string(e.what()).find(text) != std::string::npos;
    }
    return false;
}

void start_tells_versions() {
    Console console;
    CHECK(console.ask(Disc::start_server, 0, words({0}), 16) == words({1, 0x226, 0x226, 0}));
    CHECK(console.board.now() == 10 * millisecond);
}

void clock_is_bcd() {
    Console console;
    const Bytes answer = console.ask(Disc::control_server, 1, {}, 16);
    CHECK(answer == Bytes({1, 0, 0, 0, 0, 0x08, 0x59, 0x23, 0, 0x14, 0x07, 0x05, 0, 0, 0, 0}));
}

void read_with_even_address() {
    Console console;
    console.call(Disc::drive_server, 1, read_request(600, 3, main_at), 0);
    const auto events = console.finish();
    // Each sector, how far it is, both ends, how far it is, answer.
    CHECK(events.size() == 7);
    for (std::uint32_t i = 0; i < 3; ++i) {
        CHECK(events[i].address == main_at + i * sector_size && events[i].data.size() == sector_size);
        CHECK(events[i].cycle == events[0].cycle);
    }
    CHECK(events[3].address == progress_at && word(events[3].data, 0) == 0);
    CHECK(events[4].address == edges_at && events[4].data.size() == 144);
    CHECK(events[5].address == progress_at && word(events[5].data, 0) == 3 * sector_size);
    CHECK(events[6].kind == Kind::answer);
    CHECK(events[0].cycle == Timing{}.disc_read(0, 600, 3));
    check_read(main_memory(events), 600, 3, main_at);
    CHECK(console.drive.head() == 603 && console.error() == 0);
}

void reads_to_any_address() {
    std::mt19937 random(5);
    for (int i = 0; i < 200; ++i) {
        Console console(i % 2 == 0);
        const auto below = [&random](std::uint32_t end) { return static_cast<std::uint32_t>(random() % end); };
        const std::uint32_t sector = 500 + below(1000), count = 1 + below(i % 4 ? 5 : 200);
        const std::uint32_t to = main_at + 1 + below(300);
        console.call(Disc::drive_server, 1, read_request(sector, count, to), 0);
        const auto events = console.finish();
        check_read(main_memory(events), sector, count, to);
        CHECK(word(events[events.size() - 2].data, 0) == count * sector_size);
    }
}

void order_does_not_depend_on_time() {
    std::vector<ClockBoard::Event> runs[2];
    for (const bool like_the_console : {false, true}) {
        Console console(like_the_console);
        console.call(Disc::drive_server, 1, read_request(700, 100, main_at + 5), 0);
        console.call(Disc::drive_server, 5, words({900}));
        runs[like_the_console] = console.finish();
    }
    CHECK(runs[0].size() == runs[1].size());
    for (std::size_t i = 0; i < runs[0].size(); ++i) {
        const auto &fast = runs[0][i], &slow = runs[1][i];
        CHECK(fast.kind == slow.kind && fast.address == slow.address && fast.data == slow.data);
        CHECK(fast.cycle <= slow.cycle);
    }
}

void state_during_a_read() {
    Console console;
    const std::uint32_t read = console.call(Disc::drive_server, 1, read_request(600, 64, main_at), 0);
    CHECK(console.drive.busy());
    const std::uint32_t error = console.call(Disc::control_server, 4);
    const std::uint32_t state = console.call(Disc::ready_server, 0, words({1}));
    const std::uint32_t wait = console.call(Disc::ready_server, 0, words({0}));
    const std::uint32_t next = console.call(Disc::drive_server, 14);
    auto events = console.board.take_events();
    CHECK(events.size() == 2); // the drive's error and state at once
    CHECK(events[0].number == error && word(events[0].data, 0) == 0);
    CHECK(events[1].number == state && word(events[1].data, 0) == 6);
    events = console.finish();
    std::vector<std::pair<std::uint32_t, std::uint32_t>> answers;
    for (const auto& event : events)
        if (event.kind == Kind::answer) answers.emplace_back(event.number, word(event.data, 0));
    CHECK(answers.size() == 3);
    CHECK(answers[0].first == read && answers[1] == std::pair(next, 2u) && answers[2] == std::pair(wait, 2u));
}

void read_into_second_memory() {
    Console console;
    const std::uint32_t to = console.board.heap().allocate(100 * sector_size);
    console.call(Disc::drive_server, 13, read_request(600, 40, to), 0);
    const auto events = console.finish();
    for (std::uint32_t i = 0; i < 40 * sector_size; ++i)
        CHECK(console.board.all_memory()[to + i] == Outside::byte(600 + i / sector_size, i % sector_size));
    CHECK(events.back().kind == Kind::answer);
    std::uint32_t before = 0;
    for (std::size_t i = 0; i + 1 < events.size(); ++i) {
        CHECK(events[i].kind == Kind::copy && events[i].address == progress_at);
        CHECK(events[i].cycle == i * 8 * millisecond);
        CHECK(word(events[i].data, 0) >= before && word(events[i].data, 0) % (16 * sector_size) == 0);
        before = word(events[i].data, 0);
    }
    const std::uint64_t done = events.back().cycle, drive = Timing{}.disc_read(0, 600, 40);
    CHECK(done % (8 * millisecond) == 0 && done >= drive && done < drive + 8 * millisecond);
}

Bytes search_request(const std::string& path) {
    Bytes request(300, 0x55);
    std::ranges::fill(request.begin() + 36, request.end(), std::uint8_t{0});
    std::ranges::copy(path, request.begin() + 36);
    services::put(std::span(request), 292, found_at);
    return request;
}

void search_finds_a_file() {
    Console console;
    console.call(Disc::search_server, 0, search_request("\\DATA.BIN;1"));
    auto events = console.finish();
    CHECK(events.size() == 2 && events[0].address == found_at && events[0].data.size() == 36);
    CHECK(word(events[1].data, 0) == 1);
    const Bytes& entry = events[0].data;
    CHECK(word(entry, 0) == Outside::first_file && word(entry, 4) == Outside::file_size && word(entry, 32) == 0);
    CHECK(services::text(entry, 8, 16) == "DATA.BIN;1");
    CHECK(Bytes(entry.begin() + 24, entry.begin() + 32) == Bytes({0, 56, 34, 12, 14, 7, 0xD5, 0x07}));
    CHECK(console.outside.reads == 3);
    // Everything is known now.
    console.call(Disc::search_server, 0, search_request("\\data.bin;1"));
    events = console.finish();
    CHECK(events.size() == 2 && word(events[1].data, 0) == 0);
    CHECK(Bytes(events[0].data.begin(), events[0].data.begin() + 36) == Bytes(36, 0x55));
    for (const char* path : {"", "DATA.BIN;1", "\\NO\\DATA.BIN;1", "\\DATA.BIN"})
        CHECK(word(console.ask(Disc::search_server, 0, search_request(path)), 0) == 0);
    CHECK(console.outside.reads == 3);
}

void bad_sectors() {
    Console console(false);
    console.outside.bad = {601};
    console.call(Disc::drive_server, 1, read_request(600, 3, main_at), 0);
    auto events = console.finish();
    CHECK(events.size() == 3 && word(events[1].data, 0) == 0);
    CHECK(console.outside.reads == 6 + 5 * 3 && console.error() == 253);
    console.outside.reads = 0;
    console.call(Disc::drive_server, 1, read_request(600, 3, main_at, 0x101), 0); // one attempt
    (void)console.finish();
    CHECK(console.outside.reads == 1 && console.error() == 0x30);
    const std::uint32_t to = console.board.heap().allocate(3 * sector_size);
    console.call(Disc::drive_server, 13, read_request(600, 3, to), 0);
    (void)console.finish();
    CHECK(console.error() == 0x30);
    console.call(Disc::drive_server, 13, read_request(602, 3, to), 0);
    (void)console.finish();
    CHECK(console.error() == 0);
}

void wrong_kind_of_disc() {
    Console console;
    CHECK(word(console.ask(Disc::control_server, 0x22, words({1})), 0) == 1); // a CD, please
    CHECK(word(console.ask(Disc::drive_server, 14), 0) == 6);
    console.call(Disc::drive_server, 1, read_request(600, 1, main_at), 0);
    CHECK(console.finish().size() == 3 && console.outside.reads == 0 && console.error() == 253);
    CHECK(word(console.ask(Disc::control_server, 0x22, words({2})), 0) == 1);
    CHECK(word(console.ask(Disc::drive_server, 14), 0) == 2);
}

void stop_and_start() {
    Console console;
    CHECK(word(console.ask(Disc::drive_server, 6), 0) == 1);
    const std::uint64_t turning = console.board.now();
    CHECK(word(console.ask(Disc::drive_server, 7), 0) == 1);
    const std::uint64_t stopped = console.board.now();
    CHECK(word(console.ask(Disc::drive_server, 6), 0) == 1);
    CHECK(console.board.now() - stopped > turning);
}

void unknown_and_unfinished() {
    Console console;
    CHECK(stops_with("80000593 has no function 0x77", [&] { console.call(Disc::control_server, 0x77); }));
    Console second;
    CHECK(stops_with("80000595 has no function 0x2", [&] { second.call(Disc::drive_server, 2); }));
    Console third;
    CHECK(third.ask(Disc::start_server, 0, words({5}), 16).size() == 16);
    CHECK(stops_with("sceCdInit(5)", [&] { third.call(Disc::drive_server, 1, read_request(600, 1, main_at), 0); }));
    Console fourth;
    Bytes second_layer = search_request("\\DATA.BIN;1");
    second_layer[296] = 1;
    CHECK(stops_with("second layer", [&] { fourth.call(Disc::search_server, 0, second_layer); }));
}

} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[]{
        {"start tells versions", start_tells_versions},
        {"clock is BCD", clock_is_bcd},
        {"read with even address", read_with_even_address},
        {"reads to any address", reads_to_any_address},
        {"order does not depend on time", order_does_not_depend_on_time},
        {"state during a read", state_during_a_read},
        {"read into second memory", read_into_second_memory},
        {"search finds a file", search_finds_a_file},
        {"bad sectors", bad_sectors},
        {"wrong kind of disc", wrong_kind_of_disc},
        {"stop and start", stop_and_start},
        {"unknown and unfinished", unknown_and_unfinished},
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
