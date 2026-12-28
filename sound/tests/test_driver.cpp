// Tests of the driver and of the whole system that need nothing but this source. The driver runs on a machine that only
// takes notes, so that every register and value can be compared with what the register map of the chip asks for.

#include "../sound/driver.h"
#include "../sound/system.h"
#include "check.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using sound::Command;
using sound::Driver;
using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t core1 = 0x400;
constexpr std::uint32_t memory_size = 2 * 1024 * 1024;

struct Write {
    std::uint32_t offset;
    std::uint16_t value;
    friend bool operator==(const Write&, const Write&) = default;
};
using Writes = std::vector<Write>;

class FakeMachine final : public sound::Machine {
public:
    struct Transfer {
        unsigned core;
        bool to_chip;
        const std::uint8_t* place;
        Bytes data; // as it was when the transfer began
    };

    std::uint16_t read(std::uint32_t offset) override {
        ++reads;
        return registers[offset];
    }
    void write(std::uint32_t offset, std::uint16_t value) override {
        writes.push_back({offset, value});
        registers[offset] = value;
    }
    void send(unsigned core, std::span<const std::uint8_t> from) override {
        transfers.push_back({core, true, from.data(), {from.begin(), from.end()}});
        registers[0x344 + core * core1] |= 0x80; // the library waits for this bit after the interrupt
    }
    void receive(unsigned core, std::span<std::uint8_t> to) override {
        transfers.push_back({core, false, to.data(), {to.begin(), to.end()}});
        registers[0x344 + core * core1] |= 0x80;
    }
    std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) override {
        if (address > ram.size() || size > ram.size() - address) throw std::out_of_range("no such memory");
        return std::span(ram).subspan(address, size);
    }

    [[nodiscard]] bool wrote(std::uint32_t offset, std::uint16_t value) const {
        return std::ranges::find(writes, Write{offset, value}) != writes.end();
    }
    [[nodiscard]] bool touched(std::uint32_t offset) const {
        return std::ranges::any_of(writes, [&](const Write& write) { return write.offset == offset; });
    }

    std::map<std::uint32_t, std::uint16_t> registers;
    Writes writes;
    std::size_t reads = 0;
    std::vector<Transfer> transfers;
    Bytes ram = Bytes(memory_size);
};

Bytes bytes_of(const std::vector<Command>& commands) {
    Bytes bytes(commands.size() * sizeof(Command));
    if (!bytes.empty()) std::memcpy(bytes.data(), commands.data(), bytes.size());
    return bytes;
}

constexpr std::int32_t word(std::uint32_t value) { return static_cast<std::int32_t>(value); }

// A driver after command 17, because the library waits for no transfer before that.
struct Fixture {
    FakeMachine machine;
    Driver driver{machine};

    Fixture() {
        call({{17, 0, 0, 0}});
        forget();
    }
    void forget() {
        machine.writes.clear();
        machine.transfers.clear();
        machine.reads = 0;
    }
    void call(const std::vector<Command>& commands) { driver.call(0, bytes_of(commands)); }
    void run() {
        while (driver.run_waiting()) {}
    }
    void finish_transfer() {
        driver.transfer_done(1);
        run();
    }
    Writes writes_of(const std::vector<Command>& commands) {
        machine.writes.clear();
        call(commands);
        return machine.writes;
    }
    // The pitch that voice 0 gets.
    std::uint16_t pitch(std::uint32_t center, std::uint32_t note, std::int32_t fine, std::uint32_t bend,
                        std::uint32_t c) {
        const std::uint32_t b = center << 24 | note << 16 | (static_cast<std::uint32_t>(fine) & 0xFF) << 8 | bend;
        const Writes writes = writes_of({{4, 0, word(b), word(c)}});
        CHECK(writes.size() == 1 && writes[0].offset == 0x004);
        return writes[0].value;
    }
    // Where the voice plays, in bytes.
    void set_play_address(std::uint32_t voice, std::uint32_t address) {
        const std::uint32_t place = 0x1C8 + voice / 24 * core1 + voice % 24 * 12;
        machine.registers[place] = static_cast<std::uint16_t>(address >> 17);
        machine.registers[place + 2] = static_cast<std::uint16_t>(address >> 1);
    }
};

template <typename Error = std::runtime_error, typename Action>
bool throws(Action action) {
    try {
        action();
    } catch (const Error&) {
        return true;
    }
    return false;
}

// ---- Voices

void volumes_and_envelope_of_a_voice() {
    Fixture f;
    CHECK((f.writes_of({{1, 25, 0x3FFF, 0x0123}}) == Writes{{0x410, 0x3FFF}, {0x412, 0x0123}}));
    // The chip takes negative volumes as 15-bit numbers. The driver makes them one step too loud.
    CHECK((f.writes_of({{1, 0, -1, -0x3FFF}}) == Writes{{0x000, 0x7FFE}, {0x002, 0x4000}}));
    CHECK((f.writes_of({{2, 3, 0x80FF, 0x1FC5}}) == Writes{{0x036, 0x80FF}, {0x038, 0x1FC5}}));
}

void start_address_of_a_voice() {
    Fixture f;
    // Bytes become halfwords, and the start of a block of 8 of them. Each voice has 12 bytes of address registers.
    CHECK((f.writes_of({{3, 47, 0x1A234E, 0}}) == Writes{{0x5C0 + 23 * 12, 0xD}, {0x5C2 + 23 * 12, 0x11A0}}));
}

void pitch_follows_the_note() {
    Fixture f;
    CHECK(f.pitch(60, 60, 0, 0x40, 0x1000) == 4096 * 441 / 480);
    CHECK(f.pitch(60, 72, 0, 0x40, 0x1000) == 8192 * 441 / 480);
    CHECK(f.pitch(60, 48, 0, 0x40, 0x1000) == 2048 * 441 / 480);
    CHECK(f.pitch(60, 60, 0, 0x40, 0x0800) == 4096 * 441 / 480 / 2);
    // A semitone up is 4096 * 2^(1/12) = 4339, by the note, by the fine tuning or by a bend with a range of 2.
    constexpr std::uint16_t semitone = 4339 * 441 / 480;
    CHECK(f.pitch(60, 61, 0, 0x40, 0x1000) == semitone);
    CHECK(f.pitch(60, 60, 16, 0x40, 0x1000) == semitone);
    CHECK(f.pitch(60, 60, 0, 0x60, 0x02001000) == semitone);
    // One of the two wrong entries of the original's table: 144 steps down, 2435 by the formula.
    CHECK(f.pitch(60, 60, -128, 0x20, 0x02001000) == 2360 * 441 / 480);
    CHECK((f.writes_of({{4, 26, 0x3C3C0040, 0x1000}}) == Writes{{0x424, 3763}}));
}

void pitch_outside_the_table_stops() {
    Fixture f;
    CHECK(throws([&] { f.pitch(60, 60, 0, 0, 0xFF001000); }));
    CHECK(throws([&] { f.pitch(60, 60, 0, 0xFF, 0xFF001000); }));
    CHECK(!f.driver.calling());
    CHECK(f.pitch(60, 60, 0, 0x40, 0x1000) == 3763); // the driver is still good for the next call
}

void voice_switches() {
    Fixture f;
    CHECK((f.writes_of({{7, 0, 0x800001, 0x12345}}) ==
           Writes{{0x1A0, 1}, {0x1A2, 0x80}, {0x5A0, 0x2345}, {0x5A2, 1}}));
    CHECK((f.writes_of({{8, 0, 0x800001, 0x12345}}) ==
           Writes{{0x1A4, 1}, {0x1A6, 0x80}, {0x5A4, 0x2345}, {0x5A6, 1}}));
    CHECK((f.writes_of({{10, 0, 0x800001, 0x12345}}) ==
           Writes{{0x184, 1}, {0x186, 0x80}, {0x584, 0x2345}, {0x586, 1}}));
    CHECK((f.writes_of({{9, 0, 0x800001, 0x12345}}) ==
           Writes{{0x18C, 1}, {0x18E, 0x80}, {0x194, 1}, {0x196, 0x80},
                  {0x58C, 0x2345}, {0x58E, 1}, {0x594, 0x2345}, {0x596, 1}}));
}

// ---- Cores

void core_attributes() {
    Fixture f;
    f.machine.registers[0x59A] = 0xEA81;
    CHECK((f.writes_of({{5, 0, 24, 0x15}}) == Writes{{0x59A, 0xD581}})); // the noise clock, bits 8 to 13
    f.machine.registers[0x7C0] = 0;
    f.machine.registers[0x7C6] = 0x8006;
    CHECK((f.writes_of({{5, 1, 0, 0}}) == Writes{{0x7C8, 0x200}, {0x7C0, 0x20}, {0x7C6, 0x900}}));
    CHECK((f.writes_of({{5, 1, 0x801, 0}}) == Writes{{0x7C8, 0x200}, {0x7C0, 0x100}, {0x7C6, 0x1902}}));
    CHECK(f.writes_of({{5, 2, 0, 0x15}}).empty());
}

void core_volumes_and_effect_end() {
    Fixture f;
    CHECK((f.writes_of({{6, 0, 0x3FFF, 0x1234}}) == Writes{{0x760, 0x3FFF}, {0x762, 0x1234}}));
    CHECK((f.writes_of({{6, 1, 0x3FFF, 0x1234}}) == Writes{{0x788, 0x3FFF}, {0x78A, 0x1234}}));
    CHECK((f.writes_of({{21, 0, 0x3FFF, 0x1234}}) == Writes{{0x764, 0x3FFF}, {0x766, 0x1234}}));
    CHECK((f.writes_of({{21, 1, 0x3FFF, 0x1234}}) == Writes{{0x78C, 0x3FFF}, {0x78E, 0x1234}}));
    CHECK((f.writes_of({{11, 1, 0x1BFFFF, 0}}) == Writes{{0x73C, 0xD}})); // counts pieces of 128 KB
}

void effect_type_without_clearing() {
    Fixture f;
    CHECK(f.writes_of({{14, 1, 0x1111, 0x2222}}).empty()); // counts with the next change of the type
    const Writes writes = f.writes_of({{12, 1, 1, 0}});
    CHECK(!f.driver.calling());
    CHECK(f.machine.transfers.empty());
    CHECK(writes.size() == 2 + 2 + 22 * 2 + 10 + 2);
    CHECK((writes.front() == Write{0x59A, 0xC001})); // the effect is off meanwhile
    CHECK((writes[1] == Write{0x78C, 0x1111}));
    CHECK((writes[2] == Write{0x78E, 0x2222}));
    CHECK((writes.back() == Write{0x59A, 0xC081}));
    // The PlayStation's preset "room": its addresses count 4 halfwords.
    CHECK(f.machine.wrote(0x6E6, 0x7D * 4));
    CHECK(f.machine.wrote(0x79C, 0x6D80));
    CHECK(f.machine.wrote(0x7AC, 0x8000));
    // Its 0x26C0 bytes end with sound memory, so they begin at 0x1FD940, which is halfword 0xFECA0.
    CHECK(f.machine.wrote(0x6E0, 0xF));
    CHECK(f.machine.wrote(0x6E2, 0xECA0));
}

void echo_with_delay_and_feedback() {
    Fixture f;
    f.call({{14, 0, 0x1111, 0x2222}, {15, 0, 99, 0}, {16, 0, 0x40, 0}});
    CHECK(f.machine.writes.empty());
    f.call({{12, 0, 7, 0}});
    CHECK(f.machine.wrote(0x764, 0x1111));
    CHECK(f.machine.wrote(0x766, 0x2222));
    constexpr std::uint32_t half = (99 + 1) * 32;
    CHECK(f.machine.wrote(0x2EE, (2 * half - 3) * 4)); // left reflection
    CHECK(f.machine.wrote(0x2F2, (half - 3) * 4));     // right reflection
    CHECK(f.machine.wrote(0x77E, 0x40 * 0x102));
}

// The effect's memory is silenced in pieces of 1 KB. 0x26C0 bytes are nine of them and a rest of 704.
void check_clearing(const FakeMachine& machine) {
    CHECK(machine.transfers.size() == 10);
    for (std::size_t i = 0; i < 10; ++i) {
        CHECK(machine.transfers[i].core == 1);
        CHECK(machine.transfers[i].to_chip);
        CHECK(machine.transfers[i].data == Bytes(i < 9 ? 1024 : 704));
    }
    CHECK(machine.wrote(0x5A8, 0xE));
    CHECK(machine.wrote(0x5AA, 0xECA0));
    CHECK(machine.wrote(0x5AA, 0xECA0 + 9 * 512));
}

void clearing_an_effect_makes_the_call_wait() {
    Fixture f;
    f.call({{6, 0, 0x1234, 0x2345}, {14, 0, 0x111, 0x222}});
    f.forget();
    f.call({{12, 0, 0x101, 0}, {1, 0, 0x55, 0x66}});
    CHECK(f.driver.calling());
    CHECK((Writes(f.machine.writes.begin(), f.machine.writes.begin() + 4) ==
           Writes{{0x760, 0}, {0x762, 0}, {0x764, 0}, {0x766, 0}}));
    CHECK(throws<std::logic_error>([&] { f.call({}); }));
    for (int i = 0; i < 10; ++i) {
        CHECK(f.driver.calling());
        CHECK(f.machine.registers[0x760] == 0 && f.machine.registers[0x762] == 0);
        CHECK(!f.driver.run_waiting());
        f.driver.transfer_done(1);
        CHECK(f.driver.calling());
        CHECK(f.driver.next_thread() == Driver::Thread::call);
        CHECK(!f.machine.touched(0x000));
        f.run();
    }
    CHECK(!f.driver.calling());
    check_clearing(f.machine);
    CHECK(f.machine.registers[0x760] == 0x1234 && f.machine.registers[0x762] == 0x2345);
    CHECK(f.machine.registers[0x764] == 0x111 && f.machine.registers[0x766] == 0x222);
    CHECK(f.machine.registers[0x19A] == 0xC080);
    // The commands behind it come after it.
    const std::size_t count = f.machine.writes.size();
    CHECK((f.machine.writes[count - 2] == Write{0x000, 0x55}));
    CHECK((f.machine.writes[count - 1] == Write{0x002, 0x66}));
}

void clearing_an_effect_in_the_background() {
    Fixture f;
    f.call({{6, 0, 0x1234, 0x2345}});
    f.forget();
    f.call({{13, 0, 1, 0}});
    CHECK(!f.driver.calling());
    CHECK(f.driver.answer().transferring == 0); // this counts only the transfers of commands 19 and 20
    CHECK(f.machine.writes.empty());
    f.run();
    CHECK(f.machine.registers[0x760] == 0);
    for (int i = 0; i < 10; ++i) f.finish_transfer();
    check_clearing(f.machine);
    CHECK(f.machine.registers[0x760] == 0x1234 && f.machine.registers[0x762] == 0x2345);
    CHECK(f.driver.progress().jobs_done == 1);
}

void effects_need_a_core() {
    for (std::uint32_t number = 12; number <= 16; ++number)
        for (const std::int32_t core : {-1, 2}) {
            Fixture f;
            CHECK(throws([&] { f.call({{number, core, 0, 0}}); }));
            CHECK(f.machine.writes.empty());
        }
}

// ---- Calls

void init_sets_up_the_chip() {
    FakeMachine machine;
    Driver driver(machine);
    machine.registers[0x760] = 0x1234;
    driver.call(0, bytes_of({{17, 1, 0, 0}}));
    CHECK((machine.writes.front() == Write{0x7C6, 0x900}));
    CHECK(machine.registers[0x760] == 0x1234); // a warm start keeps the volumes
    CHECK(!machine.touched(0x33C));
    CHECK(machine.registers[0x19A] == 0xC080 && machine.registers[0x59A] == 0xC081);
    driver.call(0, bytes_of({{17, 0, 0, 0}}));
    for (const std::uint32_t offset : {0x760u, 0x762u, 0x764u, 0x766u, 0x76Cu, 0x76Eu})
        for (const std::uint32_t core : {0x00u, 0x28u}) CHECK(machine.registers[offset + core] == 0);
    CHECK(machine.registers[0x19A] == 0xC080 && machine.registers[0x59A] == 0xC081); // both effects are on
    CHECK(machine.registers[0x198] == 0xFF0 && machine.registers[0x598] == 0xFFC);
    CHECK(machine.registers[0x790] == 0x7FFF && machine.registers[0x792] == 0x7FFF); // core 0 is heard through core 1
    CHECK(machine.registers[0x33C] == 0xE && machine.registers[0x73C] == 0xF);
    machine.writes.clear();
    machine.registers[0x19A] = machine.registers[0x59A] = 0;
    driver.call(0, bytes_of({{17, 2, 0, 0}}));
    CHECK((machine.writes == Writes{{0x19A, 0x80}, {0x59A, 0x80}}));
}

void commands_without_effect() {
    Fixture f;
    CHECK(f.writes_of({{0, 1, 2, 3}, {23, 1, 2, 3}, {18, 0, 0, 0}}).empty());
    CHECK(f.machine.transfers.empty());
}

void unknown_commands_stop() {
    for (const std::uint32_t number : {36u, 0xFFFFFFFFu}) {
        Fixture f;
        CHECK(throws([&] { f.call({{1, 0, 1, 2}, {number, 0, 0, 0}, {1, 0, 3, 4}}); }));
        CHECK((f.machine.writes == Writes{{0x000, 1}, {0x002, 2}}));
    }
}

void number_of_commands_in_a_call() {
    Fixture f;
    CHECK(f.writes_of(std::vector(1023, Command{1, 0, 1, 2})).size() == 2 * 1023);
    CHECK(f.writes_of(std::vector(1024, Command{1, 0, 1, 2})).empty()); // the full ring looks empty
    CHECK(throws([&] { f.call(std::vector(1025, Command{1, 0, 1, 2})); }));
    CHECK(f.machine.writes.empty());
}

void other_functions_do_nothing() {
    Fixture f;
    f.driver.call(1, bytes_of({{1, 0, 1, 2}}));
    CHECK(f.machine.writes.empty());
    CHECK(f.machine.reads == 0);
    CHECK(!f.driver.calling());
}

void answer_holds_the_envelopes() {
    Fixture f;
    f.machine.registers[0x00A] = 0x1111;
    f.machine.registers[0x17A] = 0x2222;
    f.machine.registers[0x40A] = 0x3333;
    f.machine.registers[0x57A] = 0x4444;
    f.call({});
    const auto& envelope = f.driver.answer().envelope;
    CHECK(envelope[0] == 0x1111 && envelope[23] == 0x2222 && envelope[24] == 0x3333 && envelope[47] == 0x4444);
    CHECK(envelope[1] == 0);
}

// ---- Memory transfers

void transfers_go_one_after_another() {
    Fixture f;
    for (std::uint32_t i = 0; i < 0x400; ++i) f.machine.ram[0x1000 + i] = static_cast<std::uint8_t>(i * 7);
    f.call({{19, 0x1000, 0x5000, 100}, {20, 0x3000, 0x24000, 64}});
    CHECK(f.driver.answer().transferring == 1);
    CHECK(f.machine.transfers.empty()); // the other thread does it
    CHECK(f.driver.next_thread() == Driver::Thread::transfers);
    f.run();
    CHECK(f.machine.transfers.size() == 1);
    const auto& first = f.machine.transfers[0];
    CHECK(first.core == 1 && first.to_chip && first.place == &f.machine.ram[0x1000]);
    CHECK((first.data == Bytes(f.machine.ram.begin() + 0x1000, f.machine.ram.begin() + 0x1080))); // whole blocks of 64
    CHECK((f.machine.writes == Writes{{0x5AA, 0x2800}, {0x5A8, 0}, {0x59A, 0xC0A1}}));

    f.machine.writes.clear();
    f.finish_transfer();
    CHECK(f.machine.transfers.size() == 2);
    const auto& second = f.machine.transfers[1];
    CHECK(second.core == 1 && !second.to_chip && second.place == &f.machine.ram[0x3000] && second.data.size() == 64);
    CHECK((f.machine.writes == Writes{{0x59A, 0xC081}, {0x5AA, 0x2000}, {0x5A8, 1}, {0x59A, 0xC0B1}}));
}

void answer_tells_whether_a_transfer_runs() {
    for (const std::uint32_t number : {19u, 20u}) {
        Fixture f;
        f.call({{number, 0x1000, 0x5000, 64}});
        CHECK(f.driver.answer().transferring == 1);
        f.run();
        f.call({});
        CHECK(f.driver.answer().transferring == 1);
        f.driver.transfer_done(1);
        f.call({});
        CHECK(f.driver.answer().transferring == 1); // the thread has not seen the end yet
        f.run();
        f.call({});
        CHECK(f.driver.answer().transferring == 0);
        CHECK(f.driver.progress().transfer_state == 0);
    }
}

void too_many_transfers_overwrite_the_first() {
    Fixture f;
    std::vector<Command> commands;
    for (std::int32_t i = 0; i < 65; ++i) commands.push_back({19, 0x1000 + i * 64, 0x5000, 64});
    f.call(commands);
    f.run();
    for (int i = 0; i < 70; ++i) f.finish_transfer();
    CHECK(f.machine.transfers.size() == 64);
    CHECK(f.machine.transfers[0].place == &f.machine.ram[0x1000 + 64 * 64]);
    for (std::size_t i = 1; i < 64; ++i) CHECK(f.machine.transfers[i].place == &f.machine.ram[0x1000 + i * 64]);
    CHECK(f.driver.progress().jobs_done == 0); // once around
}

// ---- Streams

constexpr std::uint32_t loop_at = 0x2A000, loop_size = 0x1000, half_loop = loop_size / 2;
constexpr std::uint32_t buffer_at = 0x10000, buffer_size = 0x1800;

Command open_stream(std::uint32_t voice, std::uint32_t channels, std::uint32_t address, std::uint32_t buffer,
                    std::uint32_t size, std::uint32_t loop = loop_size) {
    return {24, word(voice << 24 | channels << 16 | loop | address >> 16), word(address << 16 | size >> 8),
            word(size << 24 | buffer)};
}

void fill_stream_buffer(FakeMachine& machine) {
    for (std::uint32_t i = 0; i < 0x4000; ++i)
        machine.ram[buffer_at + i] = static_cast<std::uint8_t>(0x80 | (i >> 4 ^ i));
}

Bytes with_flags(Bytes data, std::uint8_t first, std::uint8_t last) {
    data[1] = first;
    data[data.size() - 15] = last;
    return data;
}

Bytes part_of_buffer(const FakeMachine& machine, std::uint32_t from, std::uint32_t size) {
    const auto begin = machine.ram.begin() + static_cast<std::ptrdiff_t>(buffer_at + from);
    return {begin, begin + static_cast<std::ptrdiff_t>(size)};
}

void open_volume_and_pitch_of_streams() {
    Fixture f;
    // Voice 26 is the third of core 1.
    CHECK((f.writes_of({open_stream(26, 1, loop_at, buffer_at, buffer_size)}) ==
           Writes{{0x5C0 + 24, 1}, {0x5C2 + 24, 0x5000}, {0x426, 0x8080}, {0x428, 0x808A}}));
    CHECK((f.writes_of({{26, 1 << 23, 1 << 2, 0x12345678}}) ==
           Writes{{0x170, 0x1234}, {0x172, 0x5678}, {0x420, 0x1234}, {0x422, 0x5678}}));
    CHECK((f.writes_of({{27, 1 << 23, 1 << 2, 24000}}) == Writes{{0x174, 0x800}, {0x424, 0x800}}));
    CHECK(throws([&] { f.call({open_stream(48, 1, loop_at, buffer_at, buffer_size)}); }));
    CHECK(throws([&] { f.call({{25, 48, 0, 0}}); }));
}

void stream_refills_the_half_it_left() {
    Fixture f;
    fill_stream_buffer(f.machine);
    const auto& position = f.driver.answer().stream_position;
    f.call({open_stream(2, 1, loop_at, buffer_at, buffer_size)});
    f.forget();
    f.call({{28, 1 << 2, 0, 0}});
    f.run();
    CHECK(f.machine.transfers.size() == 1);
    CHECK(f.machine.transfers[0].data == with_flags(part_of_buffer(f.machine, 0, half_loop), 6, 2));
    CHECK((f.machine.writes == Writes{{0x5AA, loop_at / 2 & 0xFFFF}, {0x5A8, loop_at >> 17}, {0x59A, 0xC0A1}}));

    // No key-on while the data is on its way.
    CHECK(f.writes_of({}).empty());
    f.finish_transfer();
    CHECK((f.writes_of({}) == Writes{{0x1A0, 1 << 2}, {0x1A2, 0}}));
    CHECK(position[2] == 0); // the answer was made before the refill was counted

    // Exactly at the start the voice counts as not there yet.
    f.set_play_address(2, loop_at);
    f.call({});
    f.run();
    CHECK(position[2] == half_loop);
    CHECK(f.machine.transfers.size() == 1);

    struct Step {
        std::uint32_t play, to, from;
        std::uint8_t first, last;
    };
    constexpr Step steps[] = {
        {0x10, half_loop, 0x800, 2, 3},
        {half_loop + 0x10, 0, 0x1000, 6, 2},
        {0x20, half_loop, 0, 2, 3}, // the buffer begins again
        {loop_size - 0x10, 0, 0x800, 6, 2},
    };
    std::size_t count = 1;
    for (const Step& step : steps) {
        f.set_play_address(2, loop_at + step.play);
        f.machine.writes.clear();
        f.call({});
        CHECK(position[2] == step.from);
        f.run();
        CHECK(f.machine.transfers.size() == ++count);
        CHECK(f.machine.transfers.back().data ==
              with_flags(part_of_buffer(f.machine, step.from, half_loop), step.first, step.last));
        CHECK((f.machine.writes.at(0) == Write{0x5AA, static_cast<std::uint16_t>((loop_at + step.to) / 2)}));
        f.finish_transfer();
        f.call({}); // counts the refill, and orders none, because the voice is still in the same half
        f.run();
        CHECK(f.machine.transfers.size() == count);
    }
}

void stereo_stream_takes_the_channels_apart() {
    Fixture f;
    fill_stream_buffer(f.machine);
    f.call({open_stream(2, 2, 0x20000, buffer_at, 0x3000), open_stream(3, 2, 0x22000, buffer_at + 0x400, 0x3000)});
    f.forget();
    f.call({{28, 0xC, 0, 0}});
    f.run();
    CHECK(f.machine.transfers.size() == 1); // one job for each call
    f.finish_transfer();
    CHECK(f.machine.transfers.size() == 1);
    f.call({});
    f.run();
    CHECK(f.machine.transfers.size() == 2);
    CHECK(!f.machine.touched(0x1A0));
    f.finish_transfer();
    f.call({});
    CHECK((f.machine.writes.back() == Write{0x1A2, 0}));
    CHECK(f.machine.wrote(0x1A0, 0xC));
    f.call({});
    // Both channels of half a loop lie in 0x1000 bytes.
    CHECK(f.driver.answer().stream_position[2] == 0x1000 && f.driver.answer().stream_position[3] == 0x1000);
    for (std::uint32_t channel = 0; channel < 2; ++channel) {
        Bytes expected = part_of_buffer(f.machine, channel * 0x400, 0x400);
        const Bytes rest = part_of_buffer(f.machine, channel * 0x400 + 0x800, 0x400);
        expected.insert(expected.end(), rest.begin(), rest.end());
        CHECK(f.machine.transfers[channel].data == with_flags(expected, 6, 2));
    }
}

void stop_takes_a_stream_back_to_its_start() {
    Fixture f;
    f.call({open_stream(24, 1, loop_at, buffer_at, buffer_size), {28, 0, 1, 0}});
    f.run();
    f.finish_transfer();
    f.call({});
    f.call({});
    CHECK(f.driver.answer().stream_position[24] == half_loop);
    CHECK((f.writes_of({{29, 0, 1, 0}}) == Writes{{0x5A4, 1}, {0x5A6, 0}}));
    f.set_play_address(24, loop_at + 0x10);
    f.forget();
    f.call({});
    f.run();
    CHECK(f.driver.answer().stream_position[24] == 0);
    CHECK(f.machine.transfers.empty()); // it does not play any more
    CHECK(f.writes_of({{29, 0, 0, 0}}).empty());
}

void closing_a_stream_drops_its_jobs() {
    Fixture f;
    f.call({open_stream(0, 1, loop_at, buffer_at, buffer_size), open_stream(24, 1, 0x40000, buffer_at, buffer_size)});
    f.forget();
    f.call({{28, 1, 0, 0}, {25, 0, 0, 0}});
    f.run();
    f.call({});
    CHECK(f.machine.transfers.empty() && f.machine.writes.empty());

    // For a voice of core 1 the original drops the jobs of the voice with the same number on core 0.
    f.call({open_stream(0, 1, loop_at, buffer_at, buffer_size)});
    f.forget();
    f.call({{28, 1, 0, 0}, {25, 24, 0, 0}});
    f.run();
    f.call({});
    CHECK(f.machine.transfers.empty() && f.machine.writes.empty());

    // And the closed voice itself is still filled and keyed on.
    f.call({open_stream(24, 1, 0x40000, buffer_at, buffer_size)});
    f.forget();
    f.call({{28, 0, 1, 0}, {25, 24, 0, 0}});
    f.run();
    CHECK(f.machine.transfers.size() == 1);
    f.finish_transfer();
    f.call({});
    CHECK(f.machine.wrote(0x5A0, 1));
}

void init_forgets_all_streams() {
    Fixture f;
    f.call({open_stream(0, 1, loop_at, buffer_at, buffer_size)});
    f.forget();
    f.call({{28, 1, 0, 0}, {22, 0, 0, 0}});
    f.run();
    f.call({});
    CHECK(f.machine.transfers.empty() && f.machine.writes.empty());
    CHECK(f.driver.progress().stream_jobs_ordered == 0);
}

void too_long_loops_stop() {
    Fixture f;
    CHECK(throws([&] { f.call({open_stream(0, 1, loop_at, buffer_at, 0x9000, 0x9000), {28, 1, 0, 0}}); }));
}

// ---- Sound input

void input_volume_and_effect() {
    Fixture f;
    CHECK((f.writes_of({{34, 0x1234, 0x2345, 0}}) == Writes{{0x76C, 0x1234}, {0x76E, 0x2345}}));
    CHECK((f.writes_of({{35, 0, 0, 0}}) == Writes{{0x198, 0xFFC0}, {0x598, 0xFFCC}}));
    CHECK((f.writes_of({{35, 1, 0, 0}}) == Writes{{0x198, 0xFFF0}, {0x598, 0xFFFC}}));
    CHECK(f.writes_of({{35, 2, 0, 0}}).empty());
}

void input_init_plays_silence_once() {
    Fixture f;
    CHECK((f.writes_of({{30, 0, 0, 0}}) ==
           Writes{{0x76C, 0}, {0x76E, 0}, {0x19A, 0xC080}, {0x1A8, 0}, {0x1AA, 0}, {0x1B0, 1}}));
    CHECK(f.machine.transfers.size() == 1);
    CHECK(f.machine.transfers[0].core == 0 && f.machine.transfers[0].data == Bytes(0x800));
    f.driver.transfer_done(0);
    CHECK(f.machine.registers[0x1B0] == 0);
    CHECK(f.machine.transfers.size() == 1);
}

void input_sends_its_halves_in_turn() {
    for (const std::uint32_t stop : {31u, 33u}) {
        Fixture f;
        fill_stream_buffer(f.machine);
        f.call({{34, 0x1234, 0x2345, 0}});
        f.forget();
        f.call({{32, buffer_at, 0x1000, 0}});
        CHECK((f.machine.writes ==
               Writes{{0x76C, 0x1234}, {0x76E, 0x2345}, {0x19A, 0xC080}, {0x1A8, 0}, {0x1AA, 0}, {0x1B0, 1}}));
        // The position is that of the block that was fetched last; the first two are fetched together.
        constexpr std::uint32_t positions[] = {0, 0x800, 0xC00, 0, 0x400, 0x800, 0xC00};
        for (std::uint32_t i = 0; i < std::size(positions); ++i) {
            if (i != 0) f.driver.transfer_done(0);
            CHECK(f.machine.transfers.size() == i + 1);
            CHECK(f.machine.transfers[i].core == 0);
            CHECK(f.machine.transfers[i].data == part_of_buffer(f.machine, i % 4 * 0x400, 0x400));
            CHECK(f.machine.transfers[i].place == f.machine.transfers[i % 2].place);
            f.call({});
            CHECK(f.driver.answer().input_position == positions[i]);
        }
        CHECK((f.writes_of({{stop, 0, 0, 0}}) == Writes{{0x76C, 0}, {0x76E, 0}, {0x1B0, 0}}));
        f.driver.transfer_done(0);
        CHECK(f.machine.transfers.size() == std::size(positions));
    }
}

// ---- The whole system

constexpr std::uint64_t sample_time = sound::Spu2::cycles_per_sample;

struct Console {
    Bytes ram = Bytes(memory_size);
    sound::System system{ram};

    Console() {
        call({{17, 0, 0, 0}, {6, 0, 0x3FFF, 0x3FFF}, {6, 1, 0x3FFF, 0x3FFF}});
        run(1000);
        (void)take();
    }
    void call(const std::vector<Command>& commands) { system.call(0, bytes_of(commands)); }
    void run(std::uint32_t samples) { system.run_to(system.chip().now() + samples * sample_time); }
    std::vector<std::int16_t> take() { return system.take_output(); }
    // Blocks without prediction in which every sample is `level` * 0x1000.
    void put_flat_blocks(std::uint32_t address, std::uint32_t size, std::uint8_t level) {
        for (std::uint32_t i = 0; i < size; ++i)
            ram[address + i] = i % 16 < 2 ? std::uint8_t{0} : static_cast<std::uint8_t>(level << 4 | level);
    }
};

bool silent(const std::vector<std::int16_t>& samples) {
    return std::ranges::all_of(samples, [](std::int16_t sample) { return sample == 0; });
}

// The levels, in steps of 0x1000, that one side keeps for at least 100 samples.
std::vector<int> levels(const std::vector<std::int16_t>& output, std::size_t side) {
    std::vector<int> result;
    int last = 0;
    int length = 0;
    for (std::size_t i = side; i < output.size(); i += 2) {
        const int level = (output[i] + 0x8800) / 0x1000 - 8;
        length = level == last ? length + 1 : 1;
        last = level;
        if (length == 100) result.push_back(level);
    }
    return result;
}

void a_loaded_sample_is_heard() {
    Console console;
    console.put_flat_blocks(0x1000, 64, 4);
    console.ram[0x1001] = 4;
    console.ram[0x1031] = 3;
    console.call({{19, 0x1000, 0x10000, 64}});
    CHECK(console.system.driver().answer().transferring == 1);
    console.run(10);
    console.call({});
    CHECK(console.system.driver().answer().transferring == 0);
    CHECK(console.system.chip().memory(0x8001) == 0x4444);

    // The release takes 8 from the envelope with every second sample.
    console.call({{1, 0, 0x3FFF, 0x1FFF}, {2, 0, 0x00FF, 0x1FCC}, {3, 0, 0x10000, 0}, {4, 0, 0x3C3C0040, 0x1000}});
    console.run(100);
    CHECK(silent(console.take()));
    console.call({{7, 0, 1, 0}});
    console.run(1000);
    const std::vector<std::int16_t> output = console.take();
    CHECK(output[2 * 900] > 0x3D00 && output[2 * 900] <= 0x4000);
    CHECK(output[2 * 900 + 1] > 0x1E80 && output[2 * 900 + 1] <= 0x2000);
    console.call({{8, 0, 1, 0}});
    CHECK(console.system.driver().answer().envelope[0] == 0x7FFF);
    console.run(200);
    console.call({});
    CHECK(console.system.driver().answer().envelope[0] == 0x7FFF - 100 * 8);
    console.run(10000);
    console.call({});
    CHECK(console.system.driver().answer().envelope[0] == 0);
    (void)console.take();
    console.run(100);
    CHECK(silent(console.take()));
}

void a_stream_plays_around_its_buffer(std::uint32_t samples_between_calls) {
    Console console;
    constexpr std::uint32_t halves = 6;
    for (std::uint32_t i = 0; i < halves; ++i)
        console.put_flat_blocks(buffer_at + i * half_loop, half_loop, static_cast<std::uint8_t>(i + 1));
    console.call({open_stream(5, 1, loop_at, buffer_at, halves * half_loop), {26, 1 << 5, 0, 0x3FFF3FFF},
                  {27, 1 << 5, 0, 48000}, {28, 1 << 5, 0, 0}});
    // A half lasts 128 blocks of 28 samples.
    for (int frame = 0; frame < 100; ++frame) {
        console.run(samples_between_calls);
        console.call({});
        const std::uint32_t position = console.system.driver().answer().stream_position[5];
        CHECK(position < halves * half_loop && position % half_loop == 0);
    }
    const std::vector<int> heard = levels(console.take(), 0);
    // The driver's envelope (0x8080, 0x808A) decays to a sixteenth and then rises again, all within the first half. So
    // the first level comes and goes, and the count begins with the second.
    const auto second = std::ranges::find(heard, 2);
    CHECK(second - heard.begin() <= 4);
    CHECK(std::all_of(heard.begin(), second, [](int level) { return level == 0 || level == 1; }));
    CHECK(heard.end() - second > static_cast<std::ptrdiff_t>(3 * halves));
    for (auto level = second; level != heard.end(); ++level)
        CHECK(*level == static_cast<int>(static_cast<std::size_t>(level - second + 1) % halves) + 1);
    console.run(samples_between_calls); // a stop waits while a half is on its way, and the last call may have sent one
    console.call({{29, 1 << 5, 0, 0}});
    console.run(48000);
    console.call({});
    CHECK(console.system.driver().answer().envelope[5] == 0);
    CHECK(console.system.driver().answer().stream_position[5] == 0);
}

// The engine calls once for a picture: 60 times in a second, and 50 times on a European console.
void a_stream_plays_with_sixty_calls_a_second() { a_stream_plays_around_its_buffer(800); }
void a_stream_plays_with_fifty_calls_a_second() { a_stream_plays_around_its_buffer(960); }

void sound_input_is_heard() {
    Console console;
    constexpr std::uint32_t blocks = 4;
    // 256 samples for the left side, then 256 for the right, which is upside down here.
    for (std::uint32_t i = 0; i < blocks * 0x200; ++i) {
        const int level = static_cast<int>(i / 0x200 + 1) * (i % 0x200 < 0x100 ? 0x1000 : -0x1000);
        console.ram[buffer_at + 2 * i + 1] = static_cast<std::uint8_t>(static_cast<unsigned>(level) >> 8);
    }
    console.call({{34, 0x7FFF, 0x7FFF, 0}, {30, 0, 0, 0}});
    console.run(1000);
    CHECK(silent(console.take()));
    console.call({{34, 0x7FFF, 0x7FFF, 0}, {32, buffer_at, blocks * 0x400, 0}, {35, 0, 0, 0}});
    console.run(256 * 14);
    const std::vector<std::int16_t> output = console.take();
    const std::vector<int> left = levels(output, 0), right = levels(output, 1);
    CHECK(left.size() >= 3 * blocks);
    CHECK(left.size() == right.size());
    const std::size_t first = left[0] == 0 ? 1 : 0; // the half that played when the first block came
    for (std::size_t i = first; i < left.size(); ++i) {
        CHECK(left[i] == static_cast<int>((i - first) % blocks) + 1);
        CHECK(right[i] == -left[i]);
    }
    console.call({{31, 0, 0, 0}});
    console.run(10);
    (void)console.take();
    console.run(1000);
    CHECK(silent(console.take()));
}

void clearing_an_effect_ends_within_the_call() {
    Console console;
    constexpr std::uint32_t effect_at = 0x1DD940, effect_size = 0x26C0; // "room", at the end of core 0's memory
    std::ranges::fill(std::span(console.ram).subspan(0x1000, effect_size), std::uint8_t{0x55});
    console.call({{12, 0, 0, 0}, {19, 0x1000, effect_at, effect_size}});
    console.run(20);
    CHECK(console.system.chip().memory(effect_at / 2) == 0x5555);
    const std::uint64_t before = console.system.chip().now();
    console.call({{12, 0, 0x101, 0}});
    CHECK(!console.system.driver().calling());
    CHECK(console.system.chip().now() > before);
    for (std::uint32_t i = 0; i < effect_size / 2; ++i) CHECK(console.system.chip().memory(effect_at / 2 + i) == 0);
    CHECK(console.system.chip().read(0x760) == 0x3FFF);
}

void addresses_outside_the_memory_stop() {
    for (const std::uint32_t address : {memory_size, memory_size - 64, 0x1FFFFFFFu}) {
        Console console;
        CHECK(throws<std::out_of_range>([&] { console.call({{19, word(address), 0x10000, 128}}); }));
    }
    Console console;
    CHECK(throws<std::out_of_range>([&] { console.call({{32, word(memory_size - 0x400), 0x1000, 0}}); }));
    // The same memory is also there with the upper address bits set.
    Console other;
    other.ram[memory_size - 64] = 0x77;
    other.call({{19, word(0xA0000000 + memory_size - 64), 0x10000, 64}});
    CHECK(other.system.chip().memory(0x8000) == 0x77);
}

struct Test {
    std::string_view name;
    void (*run)();
};
constexpr Test tests[] = {
    {"volumes and envelope of a voice", volumes_and_envelope_of_a_voice},
    {"start address of a voice", start_address_of_a_voice},
    {"pitch follows the note", pitch_follows_the_note},
    {"pitch outside the table stops", pitch_outside_the_table_stops},
    {"voice switches", voice_switches},
    {"core attributes", core_attributes},
    {"core volumes and effect end", core_volumes_and_effect_end},
    {"effect type without clearing", effect_type_without_clearing},
    {"echo with delay and feedback", echo_with_delay_and_feedback},
    {"clearing an effect makes the call wait", clearing_an_effect_makes_the_call_wait},
    {"clearing an effect in the background", clearing_an_effect_in_the_background},
    {"effects need a core", effects_need_a_core},
    {"init sets up the chip", init_sets_up_the_chip},
    {"commands without effect", commands_without_effect},
    {"unknown commands stop", unknown_commands_stop},
    {"number of commands in a call", number_of_commands_in_a_call},
    {"other functions do nothing", other_functions_do_nothing},
    {"answer holds the envelopes", answer_holds_the_envelopes},
    {"transfers go one after another", transfers_go_one_after_another},
    {"answer tells whether a transfer runs", answer_tells_whether_a_transfer_runs},
    {"too many transfers overwrite the first", too_many_transfers_overwrite_the_first},
    {"open, volume and pitch of streams", open_volume_and_pitch_of_streams},
    {"stream refills the half it left", stream_refills_the_half_it_left},
    {"stereo stream takes the channels apart", stereo_stream_takes_the_channels_apart},
    {"stop takes a stream back to its start", stop_takes_a_stream_back_to_its_start},
    {"closing a stream drops its jobs", closing_a_stream_drops_its_jobs},
    {"init forgets all streams", init_forgets_all_streams},
    {"too long loops stop", too_long_loops_stop},
    {"input volume and effect", input_volume_and_effect},
    {"input init plays silence once", input_init_plays_silence_once},
    {"input sends its halves in turn", input_sends_its_halves_in_turn},
    {"a loaded sample is heard", a_loaded_sample_is_heard},
    {"a stream plays around its buffer", a_stream_plays_with_sixty_calls_a_second},
    {"a stream plays with 50 calls a second", a_stream_plays_with_fifty_calls_a_second},
    {"sound input is heard", sound_input_is_heard},
    {"clearing an effect ends within the call", clearing_an_effect_ends_within_the_call},
    {"addresses outside the memory stop", addresses_outside_the_memory_stop},
};

} // namespace

int main() {
    int failed = 0;
    for (const Test& test : tests) {
        try {
            test.run();
        } catch (const std::exception& error) {
            ++failed;
            std::printf("FAILED %.*s: %s\n", static_cast<int>(test.name.size()), test.name.data(), error.what());
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed == 0 ? 0 : 1;
}
