// The thread for the lists. A made-up game builds lists in its main memory, on the scratchpad and on a stack, starts them and writes
// over that memory at once. On the thread they have to do exactly what the same lists do without one, whatever the thread's speed,
// also when some of them are damaged. And what LookAhead finds has to be what running the list shows.
//   worker_test [seconds=4] [first seed=1]
#include "check.h"

#include "bytes.h"
#include "list.h"
#include "software.h"
#include "worker.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <xmmintrin.h>
#ifdef __linux__
#include <sys/resource.h>
#endif

using namespace renderer;

namespace {

using Bytes = std::vector<std::uint8_t>;
using namespace std::chrono_literals;

class Random {
public:
    explicit Random(std::uint64_t seed) : from_(seed) {}
    std::uint64_t operator()() { return from_(); }
    std::uint32_t below(std::uint64_t end) { return static_cast<std::uint32_t>(from_() % end); }
    std::uint32_t between(std::uint32_t first, std::uint32_t last) { return first + below(std::uint64_t{last} - first + 1); }
    bool one_in(unsigned n) { return below(n) == 0; }
    std::uint32_t of(std::initializer_list<std::uint32_t> all) { return all.begin()[below(all.size())]; }

private:
    std::mt19937_64 from_;
};

template <class Action>
std::string error_of(Action&& action) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

// ---- What draws

// Leaves large draws and copies out: a damaged list can ask for more pixels than there is time for.
class Small final : public Backend {
public:
    explicit Small(Memory& memory) : to_(memory) {}
    void draw(const Draw& d) override {
        const auto [left, right] = std::ranges::minmax(d.vertices, {}, &Vertex::x);
        const auto [top, bottom] = std::ranges::minmax(d.vertices, {}, &Vertex::y);
        if ((right.x - left.x) / 16 <= 128 && (bottom.y - top.y) / 16 <= 128 && d.indices.size() < 2000) to_.draw(d);
    }
    void upload(const Upload& u) override { to_.upload(u); }
    void copy(const Copy& c) override {
        if (c.from.width <= 256 && c.from.height <= 256) to_.copy(c);
    }
    Bytes download(const Area& a) override { return to_.download(a); }
    void load_palette(const PaletteLoad& p) override { to_.load_palette(p); }
    void flush_textures() override { to_.flush_textures(); }

private:
    Software to_;
};

// In the place of VU1's programs: sends what lies in the buffer it got.
class Echo final : public Vu1 {
public:
    Echo(std::span<const std::uint8_t> data, Packets& packets) : data_(data), packets_(packets) {}
    void start(std::uint32_t address, std::uint32_t top, std::uint32_t itop) override {
        if (address) throw std::runtime_error("no program begins there");
        const auto first = top % 1024, size = std::min(itop % 64, 1024 - first);
        packets_.feed(Path::program, data_.subspan(first * 16, size * 16));
    }
    void resume(std::uint32_t, std::uint32_t) override { throw std::runtime_error("no program to go on with"); }
    void upload(std::uint32_t, std::span<const std::uint8_t>) override {}

private:
    std::span<const std::uint8_t> data_;
    Packets& packets_;
};

struct Drawing { // everything that the lists change
    Memory memory;
    Small backend{memory};
    Packets packets{backend};
    List list;
    Echo programs{list.vu1_data(), packets};
};

// ---- The game and its lists

constexpr std::size_t main_size = 1 << 18, stack_at = main_size - 0x10000; // the stack is a part of the main memory
constexpr std::uint32_t on_scratchpad = 0x80000000, end_of_packet = 0x8000;
constexpr std::uint64_t no_message = 0x9E3779B97F4A7C15;

class Game {
public:
    explicit Game(Random& random) : random_(random) {}
    Bytes memory = Bytes(main_size), scratchpad = Bytes(16 << 10);

    void write_over_everything() {
        const auto value = random_();
        for (auto* const all : {&memory, &scratchpad})
            for (std::size_t i = 0; i < all->size(); i += 8) store(all->data() + i, value * (i + 1));
    }

    Kick list() {
        used_ = {0, 0, stack_at};
        const auto parts = random_.between(1, 10);
        auto at = place(16);
        Kick kick{.chcr = 0x105, .tadr = at};
        for (unsigned i = 0; i < parts; ++i) {
            const auto part = commands();
            const auto next = place(16 + 512); // most parts fit there with their tag
            switch (random_.below(3)) {
            case 0: // the tag calls a block elsewhere, and the next one follows it
                if (const auto other = place(16 + part.size())) {
                    put(at, tag(5, 0, other)); // the call goes on right behind itself
                    put(other, tag(6, part.size(), 0)), put(other + 16, part);
                }
                break;
            default: {
                const auto other = place(part.size());
                put(at, tag(3, part.size(), other)), put(other, part);
            }
            }
            put(at + 16, tag(2, 0, next)); // there is room for two tags at every place
            at = next;
        }
        put(at, tag(7, 0, 0));
        if (random_.one_in(6)) damage(kick);
        return kick;
    }
    Kick packets() { // for channel 2, without a chain
        used_ = {0, 0, stack_at};
        Bytes data;
        registers(data);
        const auto at = place(data.size());
        put(at, data);
        return {.chcr = 0x101, .madr = at, .qwc = static_cast<std::uint32_t>(data.size() / 16)};
    }

private:
    static void word(Bytes& to, std::uint32_t value) {
        to.resize(to.size() + 4);
        store(to.data() + to.size() - 4, value);
    }
    static void pair(Bytes& to, std::uint64_t low, std::uint64_t high) {
        to.resize(to.size() + 16);
        store(to.data() + to.size() - 16, low), store(to.data() + to.size() - 8, high);
    }
    static Bytes tag(std::uint64_t kind, std::size_t size, std::uint32_t address) {
        Bytes bytes;
        pair(bytes, size / 16 | kind << 28 | std::uint64_t{address} << 32, 0);
        return bytes;
    }

    // Somewhere in one of the three; what is full gives way to the main memory. Room for one tag more, so that the list can go on.
    std::uint32_t place(std::size_t size) {
        size += 32;
        auto where = random_.below(3);
        if ((where == 1 && used_[1] + size > scratchpad.size()) || (where == 2 && used_[2] + size > main_size)) where = 0;
        const auto at = static_cast<std::uint32_t>(used_[where]);
        used_[where] += size;
        return where == 1 ? at | on_scratchpad : at;
    }
    void put(std::uint32_t at, const Bytes& data) {
        auto& to = at & on_scratchpad ? scratchpad : memory;
        std::ranges::copy(data, to.begin() + (at & ~on_scratchpad));
        written_.push_back({at, static_cast<std::uint32_t>(data.size())});
    }

    std::uint64_t value_for(unsigned number) { // that a game could write
        auto& r = random_;
        const auto at = [](std::uint64_t value, unsigned bit) { return value << bit; };
        const auto format = [&] { return r.of({0x00, 0x00, 0x01, 0x02, 0x0A, 0x13, 0x14, 0x1B, 0x24, 0x2C, 0x30, 0x32}); };
        switch (number) {
        case 0x00: return at(r.below(7), 0) | at(r.below(256), 3);
        case 0x06: return at(r.below(16384), 0) | at(r.between(1, 4), 14) | at(format(), 20) | at(r.between(3, 6), 26) | at(r.between(3, 6), 30) |
                          at(r.below(8), 34) | at(r.below(16384), 37) | at(r.of({0, 0, 1, 2, 10}), 51) | at(r.below(64), 55) | at(r.below(6), 61);
        case 0x18: return 0;
        case 0x40: return at(r.between(15, 127), 16) | at(r.between(15, 127), 48);
        case 0x4C: return at(r.below(512), 0) | at(r.between(1, 4), 16) | at(r.of({0, 0, 1, 2, 10}), 24);
        case 0x4E: return at(r.below(512), 0) | at(r.of({0, 1, 2, 10}), 24) | at(r.below(2), 32);
        case 0x50: return at(r.below(16384), 0) | at(r.between(1, 4), 16) | at(format(), 24) | at(r.below(16384), 32) | at(r.between(1, 4), 48) | at(format(), 56);
        case 0x51: return at(r.below(64), 0) | at(r.below(64), 16) | at(r.below(64), 32) | at(r.below(64), 48) | at(r.below(4), 59);
        case 0x52: return at(r.between(1, 40), 0) | at(r.between(1, 40), 32);
        case 0x53: return r.of({1, 2, 2, 3});
        default: return r();
        }
    }
    void registers(Bytes& to) {
        const auto count = random_.between(1, 16);
        pair(to, count | end_of_packet | 1ull << 60, 0xE);
        for (unsigned i = 0; i < count; ++i) {
            const auto number = random_.of({0x00, 0x06, 0x08, 0x14, 0x18, 0x3B, 0x3F, 0x40, 0x42, 0x47, 0x4C, 0x4E, 0x50, 0x51, 0x52, 0x53, 0x60, 0x61, 0x62});
            pair(to, value_for(number), number);
        }
    }

    Bytes commands() {
        auto& r = random_;
        Bytes all, packet;
        const auto direct = [&] {
            word(all, 0), word(all, 0), word(all, 0), word(all, 0x50000000 | static_cast<std::uint32_t>(packet.size() / 16));
            all.insert(all.end(), packet.begin(), packet.end());
        };
        switch (r.below(7)) {
        case 0: registers(packet), direct(); break;
        case 1: { // a picture, whole or not
            const auto quadwords = r.between(1, 60);
            pair(packet, 4 | 1ull << 60, 0xE);
            for (const auto number : {0x50u, 0x51u, 0x52u}) pair(packet, value_for(number), number);
            pair(packet, 0, 0x53), pair(packet, quadwords | end_of_packet | 2ull << 58, 0);
            for (unsigned i = 0; i < quadwords; ++i) pair(packet, r(), r());
            direct();
            break;
        }
        case 2: { // vertices: ST, RGBAQ, XYZF2
            const auto count = r.between(1, 30);
            pair(packet, count | end_of_packet | 1ull << 46 | value_for(0) << 47 | 3ull << 60, 0x412);
            for (unsigned i = 0; i < count; ++i) {
                pair(packet, r() & 0x3F7FFFFF3F7FFFFF, 0x3F800000), pair(packet, r() & 0x000000FF000000FF, r() & 0x000000FF000000FF);
                pair(packet, r() & 0x000003FF000003FF, r() & ~(1ull << 47));
            }
            direct();
            break;
        }
        case 3: { // points for VU1, which sends them
            const auto count = r.between(1, 20);
            for (const auto code : {0x01000101u, 0x03000000 | r.below(512), 0x02000000 | r.below(512), 0x04000001 + count, 0u, 0u, 0u}) word(all, code);
            word(all, 0x6C008000 | (count + 1) << 16);
            pair(all, count | end_of_packet | 1ull << 46 | value_for(0) << 47 | 1ull << 60, r.of({4, 5, 1}));
            for (unsigned i = 0; i < count; ++i) pair(all, r() & 0x000003FF000003FF, r() & ~(1ull << 47));
            for (const auto code : {0x14000000u, 0x11000000u, 0u, 0u}) word(all, code);
            break;
        }
        case 4: { // numbers for VU1 in any format, with gaps or filled up
            const auto cycle = r.below(5), write = r.below(5);
            constexpr unsigned bytes_of[]{4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
            unsigned format;
            do format = r.below(16);
            while (!bytes_of[format]);
            const auto count = r.between(1, 60);
            const auto lengths = std::max(write, 1u), taken = !cycle && !write ? 1 : cycle;
            const auto elements = taken >= lengths ? count : count / lengths * taken + std::min(count % lengths, taken);
            word(all, 0x01000000 | write << 8 | cycle);
            word(all, 0x60000000 | r.below(2) << 28 | format << 24 | count << 16 | r.below(2) << 14 | r.below(1024));
            for (unsigned i = 0; i < (elements * bytes_of[format] + 3) / 4; ++i) word(all, static_cast<std::uint32_t>(r()));
            break;
        }
        case 5: // only running it shows that something is wrong
            if (r.one_in(5)) {
                if (r.one_in(2)) pair(packet, 1 | end_of_packet | 1ull << 60, 0xE), pair(packet, 0, 0x70), direct(); // no such register
                else word(all, r.of({0x14000001, 0x17000000}));
                break;
            }
            [[fallthrough]];
        default: // for the processor
            for (unsigned i = r.between(1, 4); i; --i) word(all, r.of({0x00000000, 0x80000000, 0x07000000 | r.below(65536), 0x87000000 | r.below(65536)}));
        }
        while (all.size() % 16) word(all, 0);
        return all;
    }

    void damage(Kick& kick) {
        const auto [at, size] = written_[written_.size() - 1 - random_.below(std::min<std::size_t>(written_.size(), 12))];
        auto& to = at & on_scratchpad ? scratchpad : memory;
        const auto spot = to.data() + (at & ~on_scratchpad) + random_.below(size / 4) * 4;
        switch (random_.below(5)) {
        case 0: store(spot, static_cast<std::uint32_t>(random_())); break;
        case 1: store(spot, load<std::uint32_t>(spot) ^ 1u << random_.below(32)); break;
        case 2: store(spot, random_.of({0x7D000000, 0x14000001, 0x17000000, 0x50000000, 0x51000003, 0x4A000000, 0x30000000})); break;
        case 3: store(spot, std::uint32_t{random_.below(256)}); break;
        default: kick.chcr ^= 1u << random_.below(9); break;
        }
    }

    Random& random_;
    std::array<std::size_t, 3> used_{}; // main memory, scratchpad, stack
    std::vector<std::pair<std::uint32_t, std::uint32_t>> written_;
};

// ---- With and without the thread

struct Run {
    std::uint64_t lists = 0, refused = 0, failed = 0, interrupts = 0, messages = 0, downloads = 0, full = 0;
};

using Told = std::array<std::uint64_t, 3>; // the last SIGNAL, FINISH and LABEL
Told told_by(const Packets& packets) { return {packets.registers()[0x60], packets.registers()[0x61], packets.registers()[0x62]}; }
void forget_told(Packets& packets) {
    auto& registers = const_cast<Registers&>(packets.registers());
    registers[0x60] = registers[0x61] = registers[0x62] = no_message;
}

void play(std::uint64_t seed, Run& run) {
    Random random(seed), delays(seed + 1);
    Game game(random);
    const auto plain = std::make_unique<Drawing>(), threaded = std::make_unique<Drawing>();
    LookAhead ahead;
    Pool<ListData> pool;
    std::vector<std::string> expected, thrown;

    Worker::Options options;
    options.at_once = random.one_in(8);
    if (random.one_in(3)) options.most_jobs = random.between(1, 4);
    if (random.one_in(3)) options.most_bytes = random.between(1, 4000);
    if (!random.one_in(4)) options.around = [&delays] {
        if (!delays.one_in(3)) return;
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(delays.below(300)); // a sleep can take much longer
        while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
    };
    Worker worker(options);
    const auto wait = [&](Worker::Ticket ticket) {
        for (;;) { // each failure comes out of a wait of its own
            const auto error = error_of([&] { worker.wait(ticket); });
            if (error.empty()) return;
            thrown.push_back(error);
        }
    };
    const auto compare = [&] {
        wait(worker.posted());
        CHECK(thrown == expected);
        CHECK(!std::memcmp(plain->memory.bytes().data(), threaded->memory.bytes().data(), Memory::size));
        CHECK(std::ranges::equal(plain->list.vu1_data(), threaded->list.vu1_data()));
        CHECK(plain->packets.registers() == threaded->packets.registers());
        CHECK(plain->list.vif.next_top == threaded->list.vif.next_top && plain->list.vif.mark == threaded->list.vif.mark);
    };

    Worker::Ticket field_before = 0;
    for (unsigned field = 0; field < 12; ++field) {
        for (auto lists = random.between(1, 6); lists; --lists) {
            game.write_over_everything();
            const bool commands = !random.one_in(6);
            const auto kick = commands ? game.list() : game.packets();
            ++run.lists;

            // The game's side: copy, look ahead
            auto data = pool.take();
            LookAhead::Found found;
            const auto before = ahead;
            const auto refused = error_of([&] {
                (commands ? List::collect : List::collect_packets)(kick, game.memory, game.scratchpad, *data, nullptr);
                found = commands ? ahead.list(*data) : ahead.packets(data->stream);
            });
            if (!refused.empty()) { // running it would have failed as well
                ahead = before;
                const auto other = std::make_unique<Drawing>();
                other->list.vif = plain->list.vif;
                CHECK(!error_of([&] { (void)other->list.run(kick, game.memory, game.scratchpad, other->programs, other->packets); }).empty());
                ++run.refused;
                continue;
            }

            // The same list without a thread, from the memory itself
            forget_told(plain->packets);
            std::vector<std::uint32_t> noticed;
            const auto error = error_of([&] {
                if (commands) noticed = plain->list.run(kick, game.memory, game.scratchpad, plain->programs, plain->packets);
                else plain->list.run_packets(kick, game.memory, game.scratchpad, plain->packets);
            });
            std::uint64_t bytes = 0;
            for (const auto& place : List::places(kick, game.memory, game.scratchpad)) bytes += place.size;
            CHECK(bytes == data->bytes);
            if (error.empty()) {
                Told last{no_message, no_message, no_message};
                for (const auto& message : found.messages) last[message.number - 0x60] = message.value, ++run.messages;
                CHECK(noticed == found.noticed);
                CHECK(told_by(plain->packets) == last);
                run.interrupts += noticed.size();
            } else { // LookAhead does not know where the list has ended
                expected.push_back(error), ++run.failed;
                ahead = {};
                ahead.cycle_length = plain->list.vif.cycle_length, ahead.write_length = plain->list.vif.write_length;
            }

            // And on the thread
            const auto job = [&pool, &to = *threaded, given = data.get(), commands] {
                const auto list = pool.hold(given);
                forget_told(to.packets);
                if (commands) (void)to.list.run(*list, to.programs, to.packets);
                else to.list.run_packets(*list, to.packets);
            };
            const auto posted = worker.posted(), bytes_held = std::uint64_t{data->stream.size()};
            for (std::string full; !(full = error_of([&] { worker.post(job, bytes_held); })).empty(); ++run.full) thrown.push_back(full); // no room behind a failure
            (void)data.release();
            CHECK(worker.posted() == posted + 1);
            game.write_over_everything();

            if (random.one_in(12)) {
                wait(worker.posted());
                CHECK(plain->packets.take_download() == threaded->packets.take_download());
                ++run.downloads;
            }
        }
        wait(field_before); // the picture before the last one
        field_before = worker.posted();
        if (field % 6 == 5) compare();
    }
    compare();
}

// ---- The thread alone

void test_order() {
    for (const bool at_once : {false, true}) {
        Worker::Options options;
        options.at_once = at_once, options.most_jobs = 8;
        Worker worker(options);
        std::vector<int> done;
        worker.wait();
        for (int i = 0; i < 1000; ++i) CHECK(worker.post([&done, i] { done.push_back(i); }) == static_cast<Worker::Ticket>(i + 1));
        CHECK(worker.posted() == 1000);
        worker.wait();
        CHECK(done.size() == 1000 && std::ranges::is_sorted(done));
    }
}

void test_ticket() { // waiting for one job does not wait for the next
    std::atomic<bool> go{false}, first{false};
    Worker worker;
    const auto ticket = worker.post([&] { first = true; });
    worker.post([&] { while (!go) std::this_thread::yield(); });
    worker.wait(ticket);
    CHECK(first);
    worker.wait(ticket);
    go = true;
    worker.wait();
}

void test_bounds() {
    std::atomic<bool> go{false};
    std::atomic<int> done{0};
    Worker::Options options;
    options.most_jobs = 100, options.most_bytes = 1000;
    Worker worker(options);
    worker.post([&] { while (!go) std::this_thread::yield(); });
    worker.post([&] { ++done; }, 5000); // larger than all that may wait: it waits alone
    std::thread opens([&] { std::this_thread::sleep_for(20ms), go = true; });
    worker.post([&] { ++done; }, 1); // blocks until the large one has begun
    CHECK(go);
    worker.wait();
    CHECK(done == 2);
    opens.join();
}

void test_failure() {
    for (const bool at_once : {false, true}) {
        Worker::Options options;
        options.at_once = at_once, options.most_jobs = 2;
        Worker worker(options);
        std::atomic<int> done{0};
        const auto before = worker.post([&] { ++done; });
        const auto bad = worker.post([] { throw std::runtime_error("first"); });
        const auto behind = worker.post([&] { ++done; });
        std::this_thread::sleep_for(5ms);
        worker.wait(before); // the failure lies behind what is waited for, and comes later
        CHECK(done == 1);
        CHECK(error_of([&] { worker.wait(bad); }) == "first");
        worker.wait(behind);
        CHECK(done == 2);

        worker.post([] { throw std::runtime_error("second"); });
        worker.post([&] { ++done; }), worker.post([&] { ++done; });
        CHECK(error_of([&] { worker.post([&] { done = 100; }); }) == "second"); // there is no room for this one
        worker.wait();
        CHECK(done == 4);
        worker.post([] { throw std::runtime_error("nobody hears of this one"); });
    }
}

void test_end() {
    std::atomic<int> done{0};
    const auto held = std::make_shared<int>(0);
    {
        Worker worker;
        worker.post([&] { std::this_thread::sleep_for(10ms), ++done; });
        for (int i = 0; i < 100; ++i) worker.post([&, held] { ++done, std::this_thread::sleep_for(1ms); });
    }
    CHECK(done < 100 && held.use_count() == 1);
    { Worker never_used; }
    for (int i = 0; i < 50; ++i) { // ends at any moment
        Worker worker;
        if (i % 2) worker.post([] { throw std::runtime_error("lost"); });
        for (int k = 0; k < i % 5; ++k) worker.post([&] { ++done; });
    }
}

void test_no_thread() { // the system gives none: then the job was not taken, and later ones run
#ifdef __linux__
    rlimit before{};
    CHECK(!getrlimit(RLIMIT_NPROC, &before));
    const rlimit none{0, before.rlim_max};
    CHECK(!setrlimit(RLIMIT_NPROC, &none));
    Worker worker;
    int done = 0;
    const auto error = error_of([&] { worker.post([&] { ++done; }); }); // the limit does not hold for an administrator
    CHECK(!setrlimit(RLIMIT_NPROC, &before));
    const auto taken = error.empty() ? 1u : 0u;
    CHECK(worker.posted() == taken);
    CHECK(worker.post([&] { done += 10; }) == taken + 1);
    worker.wait();
    CHECK(done == 10 + static_cast<int>(taken));
#endif
}

void test_float_mode() {
    const auto mode = _mm_getcsr();
    unsigned seen = 0;
    Worker worker;
    _mm_setcsr(mode | 0xE040);
    worker.post([&] { seen = _mm_getcsr(); });
    _mm_setcsr(mode);
    worker.wait();
    CHECK((seen & 0xFFC0) == ((mode | 0xE040) & 0xFFC0));
    worker.post([&] { seen = _mm_getcsr(); });
    worker.wait();
    CHECK((seen & 0xFFC0) == (mode & 0xFFC0));
}

void test_scenery() {
    struct Visit final : Scenery {
        mutable unsigned visits = 0;
        void draw(List& list, Vu1&, Packets&) const override {
            CHECK(list.vif.mark == 7); // the return has run, the following tag has not
            ++visits;
        }
    };
    Bytes memory(64), scratchpad(16);
    store(memory.data(), 0x50000000u);
    store(memory.data() + 4, 32u);
    store(memory.data() + 16, 0x70000000u);
    store(memory.data() + 24, 0x07000009u);
    store(memory.data() + 32, 0x60000000u);
    store(memory.data() + 40, 0x07000007u);
    ListData clean, annotated;
    const Kick kick{0x45};
    List::collect(kick, memory, scratchpad, clean, nullptr);
    List::returned = [](ListData& data, std::uint32_t next) {
        CHECK(next == 16);
        auto visit = std::make_shared<Visit>();
        visit->offset = data.stream.size();
        data.scenery.push_back(visit);
    };
    List::collect(kick, memory, scratchpad, annotated, nullptr);
    List::returned = nullptr;
    CHECK(annotated.scenery.size() == 1);
    const auto& visit = static_cast<const Visit&>(*annotated.scenery.front());
    // The channel counts each tag read and the eight command bytes it copies.
    CHECK(clean.bytes == 3 * (16 + 8) && annotated.bytes == clean.bytes);
    // Keep the actual VIF stream while discounting the CALL and its
    // sublist. Accounting must resume at the ordinary END after RET.
    ListData extra;
    List::extra_packet = [](std::uint32_t tag) { return tag == 0; };
    List::collect(kick, memory, scratchpad, extra, nullptr);
    List::extra_packet = nullptr;
    CHECK(extra.bytes == 16 + 8);
    CHECK(extra.stream.size() == clean.stream.size());
    CHECK(!std::memcmp(clean.stream.data(), extra.stream.data(), clean.stream.size()));
    CHECK(clean.stream.size() == 24 && annotated.stream.size() == clean.stream.size());
    CHECK(!std::memcmp(clean.stream.data(), annotated.stream.data(), clean.stream.size()));
    const auto expected = LookAhead{}.list(clean).noticed;
    CHECK(expected.size() == 2 && LookAhead{}.list(annotated).noticed == expected && visit.visits == 0);
    auto test = std::make_unique<Drawing>();
    CHECK(test->list.run(annotated, test->programs, test->packets) == expected);
    CHECK(test->list.vif.mark == 9 && visit.visits == 1);
    List::collect(kick, memory, scratchpad, annotated, nullptr);
    CHECK(annotated.scenery.empty());
}

void test_pool() {
    Pool<ListData> pool;
    const ListData* first;
    {
        auto data = pool.take();
        first = data.get();
        CHECK(pool.take().get() != first);
    }
    auto again = pool.take();
    CHECK(again.get() == first);
}

} // namespace

int main(int count, char** arguments) try {
    const double seconds = count > 1 ? std::atof(arguments[1]) : 4;
    auto seed = count > 2 ? std::strtoull(arguments[2], nullptr, 10) : 1;
    test_order(), test_ticket(), test_bounds(), test_failure(), test_end(), test_no_thread(), test_float_mode(), test_pool();
    test_scenery();
    Run run;
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    unsigned games = 0;
    for (; !games || std::chrono::steady_clock::now() < until; ++games, ++seed) {
        try {
            play(seed, run);
        } catch (const std::exception& error) {
            throw std::runtime_error("game " + std::to_string(seed) + ": " + error.what());
        }
    }
    std::printf("%u games, %llu lists: %llu refused, %llu failed on the way, %llu without room behind those; %llu interrupts, %llu messages, %llu read back\n", games,
                static_cast<unsigned long long>(run.lists), static_cast<unsigned long long>(run.refused), static_cast<unsigned long long>(run.failed),
                static_cast<unsigned long long>(run.full), static_cast<unsigned long long>(run.interrupts), static_cast<unsigned long long>(run.messages),
                static_cast<unsigned long long>(run.downloads));
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAILED: " << error.what() << '\n';
    return 1;
}
