// Tests of the sound chip that need nothing but this source.

#include "../sound/spu2.h"
#include "check.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <span>
#include <string_view>
#include <vector>

namespace {

using sound::Spu2;

constexpr std::uint32_t core1 = 0x400;
constexpr std::uint32_t volumes0 = 0x760, volumes1 = 0x788;
constexpr std::uint32_t sample_time = Spu2::cycles_per_sample;
constexpr std::uint32_t sound_at = 0x5000; // in halfwords

void run_samples(Spu2& chip, std::uint32_t count) { chip.run_to(chip.now() + std::uint64_t{count} * sample_time); }

void write_address(Spu2& chip, std::uint32_t offset, std::uint32_t address) {
    chip.write(offset, static_cast<std::uint16_t>(address >> 16));
    chip.write(offset + 2, static_cast<std::uint16_t>(address));
}

std::uint32_t read_address(Spu2& chip, std::uint32_t offset) {
    return static_cast<std::uint32_t>(chip.read(offset)) << 16 | chip.read(offset + 2);
}

// A block without prediction in which every sample is `nibble` * 4096 >> `shift`.
std::array<std::uint8_t, 16> flat_block(std::uint8_t flags, std::uint8_t nibble = 4, std::uint8_t shift = 0) {
    std::array<std::uint8_t, 16> block;
    block.fill(static_cast<std::uint8_t>(nibble << 4 | nibble));
    block[0] = shift;
    block[1] = flags;
    return block;
}

void put_blocks(Spu2& chip, const std::vector<std::array<std::uint8_t, 16>>& blocks) {
    write_address(chip, core1 + 0x1A8, sound_at);
    for (const auto& block : blocks) chip.write_memory(1, block);
}

// Voice 0 of core 1 at 48 kHz, as loud as it gets, with an attack that takes three samples. The envelope then stays up.
void open_voice(Spu2& chip, std::uint16_t adsr1 = 0x00FF, std::uint16_t adsr2 = 0x1FC0) {
    chip.write(core1 + 0x188, 1);
    chip.write(core1 + 0x190, 1);
    chip.write(core1 + 0x198, 0xC00);
    chip.write(volumes1, 0x3FFF);
    chip.write(volumes1 + 2, 0x3FFF);
    chip.write(core1 + 0x0, 0x3FFF);
    chip.write(core1 + 0x2, 0x1FFF);
    chip.write(core1 + 0x4, 0x1000);
    chip.write(core1 + 0x6, adsr1);
    chip.write(core1 + 0x8, adsr2);
    write_address(chip, core1 + 0x1C0, sound_at);
}

void key_on(Spu2& chip) { chip.write(core1 + 0x1A0, 1); }
void key_off(Spu2& chip) { chip.write(core1 + 0x1A4, 1); }
std::uint16_t envelope(Spu2& chip) { return chip.read(core1 + 0xA); }

template <typename Action>
bool throws(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool silent(const std::vector<std::int16_t>& samples) {
    return std::ranges::all_of(samples, [](std::int16_t sample) { return sample == 0; });
}

void registers_keep_what_is_written() {
    Spu2 chip;
    for (const std::uint32_t offset : {0x006u, 0x180u, 0x2E4u, 0x33Cu, 0x344u, 0x596u, 0x760u, 0x79Cu, 0x7C0u}) {
        chip.write(offset, 0x1234);
        CHECK(chip.read(offset) == 0x1234);
    }
    chip.reset();
    CHECK(chip.read(0x180) == 0);
    CHECK(throws([&] { (void)chip.read(0x800); }));
    CHECK(throws([&] { chip.write(0x800, 0); }));
}

void volumes_show_their_level() {
    Spu2 chip;
    chip.write(0x000, 0x1000);
    chip.write(volumes0 + 2, 0x7000); // the top half of the range is negative
    CHECK(chip.read(0x00C) == 0x2000);
    CHECK(chip.read(volumes0 + 0x12) == 0xE000);
    chip.write(0x000, 0x8000); // rises as fast as it can: 7 * 0x800 each sample
    run_samples(chip, 1);
    CHECK(chip.read(0x00C) == 0x2000 + 0x3800);
    run_samples(chip, 10);
    CHECK(chip.read(0x00C) == 0x7FFF);
}

void silent_voices_go_on_sweeping() {
    Spu2 chip;
    chip.write(0x010, 0x8000 | 0x20); // voice 1, slowly
    chip.write(0x012, 0x1000);        // its right side stands still
    run_samples(chip, 200);
    const auto first = chip.read(0x01C);
    CHECK(first > 0 && chip.read(0x01E) == 0x2000);
    chip.write(0x010, 0x0800);
    run_samples(chip, 200);
    CHECK(chip.read(0x01C) == 0x1000);
    chip.write(0x012, 0xA000 | 0x20); // now the right one goes down
    run_samples(chip, 200);
    CHECK(chip.read(0x01C) == 0x1000 && chip.read(0x01E) < 0x2000);
}

void status_bits_stay_until_written() {
    Spu2 chip;
    chip.set_status(1, 0x80);
    chip.set_status(1, 0x01);
    CHECK(chip.read(core1 + 0x344) == 0x81);
    CHECK(chip.read(0x344) == 0);
    chip.write(core1 + 0x344, 0);
    CHECK(chip.read(core1 + 0x344) == 0);
}

void unknown_features_stop() {
    Spu2 chip;
    CHECK(throws([&] { chip.write(0x19A, 0x40); }));
    CHECK(throws([&] { chip.write(0x1B0, 2); }));
    CHECK(throws([&] { chip.write(core1 + 0x1B0, 1); }));
    CHECK(throws([&] { chip.write_memory(2, {}); }));
    const std::array<std::uint8_t, 4> data{};
    CHECK(throws([&] { chip.feed(0, data); }));
}

void time_makes_samples() {
    Spu2 chip;
    chip.run_to(767);
    CHECK(chip.take_output().empty());
    chip.run_to(768);
    CHECK(chip.take_output().size() == 2);
    chip.run_to(100); // not back
    CHECK(chip.now() == 768);
    chip.run_to(768 * 10 + 5);
    CHECK(chip.take_output().size() == 18);
    chip.reset(); // the next sample is counted from here
    chip.run_to(768 * 11 + 4);
    CHECK(chip.take_output().empty());
    chip.run_to(768 * 11 + 5);
    CHECK(chip.take_output().size() == 2);
}

void transfers_move_the_address() {
    Spu2 chip;
    const std::array<std::uint8_t, 7> data{1, 2, 3, 4, 5, 6, 7};
    write_address(chip, 0x1A8, 0xFFFFE);
    chip.write_memory(0, data);
    CHECK(chip.memory(0xFFFFE) == 0x0201);
    CHECK(chip.memory(0xFFFFF) == 0x0403);
    CHECK(chip.memory(0) == 0x0605); // the memory is a circle
    CHECK(chip.memory(1) == 0);
    CHECK(read_address(chip, 0x1A8) == 1);
    chip.write(0x1AC, 0xBEEF);
    CHECK(chip.memory(1) == 0xBEEF);
    CHECK(read_address(chip, 0x1A8) == 2);

    write_address(chip, 0x1A8, 0xFFFFF);
    const std::vector<std::uint8_t> back = chip.read_memory(0, 6);
    CHECK((back == std::vector<std::uint8_t>{3, 4, 5, 6, 0xEF, 0xBE}));
    CHECK(read_address(chip, 0x1A8) == 2);
    CHECK(throws([&] { (void)chip.read_memory(0, 3); }));
}

void voice_plays_a_block() {
    Spu2 chip;
    put_blocks(chip, {flat_block(4), flat_block(3)});
    open_voice(chip);
    key_on(chip);
    run_samples(chip, 200);
    const std::vector<std::int16_t> output = chip.take_output();
    CHECK(output[0] == 0); // the envelope starts at zero
    // Every sample is 0x4000. Filter, envelope and two volumes lose a little of it; the right side has half the volume.
    CHECK(output[2 * 150] > 0x3E00 && output[2 * 150] <= 0x4000);
    CHECK(output[2 * 150 + 1] > 0x1F00 && output[2 * 150 + 1] <= 0x2000);
    CHECK(output[2 * 150] == output[2 * 190]);
}

void core0_is_heard_through_core1() {
    Spu2 chip;
    write_address(chip, 0x1A8, sound_at);
    chip.write_memory(0, flat_block(7));
    chip.write(0x188, 1);
    chip.write(0x198, 0x800);
    chip.write(volumes0, 0x3FFF);
    chip.write(0x000, 0x3FFF);
    chip.write(0x004, 0x1000);
    chip.write(0x006, 0x000F);
    write_address(chip, 0x1C0, sound_at);
    chip.write(volumes1, 0x3FFF);
    chip.write(volumes1 + 8, 0x7FFF);
    chip.write(0x1A0, 1);
    run_samples(chip, 50);
    CHECK(silent(chip.take_output())); // core 1 has not opened its external input
    chip.write(core1 + 0x198, 0x008);
    run_samples(chip, 50);
    CHECK(chip.take_output()[80] > 0x3E00);
}

void envelope_walks_through_its_phases() {
    Spu2 chip;
    put_blocks(chip, {flat_block(7)});
    open_voice(chip, 0x0003, 0x1FC0); // fastest attack and decay, sustain level 0x2000, sustain stands still
    key_on(chip);
    run_samples(chip, 1);
    CHECK(envelope(chip) == 0x3800);
    run_samples(chip, 1);
    CHECK(envelope(chip) == 0x7000);
    run_samples(chip, 1);
    CHECK(envelope(chip) == 0x7FFF);
    run_samples(chip, 1); // halves with every sample
    CHECK(envelope(chip) == 0x3FFF);
    run_samples(chip, 1);
    const std::uint16_t sustained = envelope(chip);
    CHECK(sustained <= 0x2000 && sustained > 0x1F00);
    run_samples(chip, 1000);
    CHECK(envelope(chip) == sustained);
}

void key_off_releases() {
    Spu2 chip;
    put_blocks(chip, {flat_block(7)});
    open_voice(chip, 0x00FF, 0x1FC0 | 0x0C); // release: 8 less every second sample
    key_on(chip);
    run_samples(chip, 100);
    CHECK(envelope(chip) == 0x7FFF);
    key_off(chip);
    run_samples(chip, 200);
    CHECK(envelope(chip) == 0x7FFF - 100 * 8);
    run_samples(chip, 10000);
    CHECK(envelope(chip) == 0);
    (void)chip.take_output();
    run_samples(chip, 100);
    CHECK(silent(chip.take_output()));
}

void end_without_loop_stops_the_voice() {
    Spu2 chip;
    put_blocks(chip, {flat_block(4), flat_block(1)});
    open_voice(chip);
    key_on(chip);
    run_samples(chip, 55);
    CHECK(chip.read(core1 + 0x340) == 0);
    CHECK(envelope(chip) == 0x7FFF);
    run_samples(chip, 1);
    CHECK(chip.read(core1 + 0x340) == 1);
    CHECK(envelope(chip) == 0);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at); // at the loop address, although it stopped
    chip.write(core1 + 0xA, 0x7FFF); // a new envelope does not start it again
    (void)chip.take_output();
    run_samples(chip, 10);
    CHECK(silent(chip.take_output()));
    key_on(chip);
    CHECK(chip.read(core1 + 0x340) == 0);
}

void loop_and_play_address() {
    Spu2 chip;
    put_blocks(chip, {flat_block(0), flat_block(4), flat_block(0), flat_block(3)});
    open_voice(chip);
    key_on(chip);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at);
    run_samples(chip, 28);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 8);
    CHECK(read_address(chip, core1 + 0x1C4) == sound_at + 8); // the block says that the loop starts here
    run_samples(chip, 56);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 24);
    CHECK(chip.read(core1 + 0x340) == 0);
    run_samples(chip, 28);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 8);
    CHECK(chip.read(core1 + 0x340) == 1);
    CHECK(envelope(chip) == 0x7FFF);
}

void pitch_sets_the_speed() {
    Spu2 chip;
    put_blocks(chip, std::vector(20, flat_block(0)));
    open_voice(chip);
    chip.write(core1 + 0x4, 0x2000);
    key_on(chip);
    run_samples(chip, 28);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 16);
    chip.write(core1 + 0x4, 0xFFFF); // no faster than four samples in one
    run_samples(chip, 28);
    CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 16 + 32);
}

// A voice can follow the one before it, and only that one: a voice further ahead does not count when the one between them is silent.
void pitch_follows_the_voice_before() {
    for (const unsigned follower : {1u, 2u}) {
        Spu2 chip;
        put_blocks(chip, std::vector(20, flat_block(0)));
        open_voice(chip);
        const std::uint32_t voice = core1 + 0x10 * follower, play_address = core1 + 0x1C8 + 0xC * follower;
        chip.write(voice + 0x4, 0x1000);
        chip.write(voice + 0x6, 0x00FF);
        chip.write(voice + 0x8, 0x1FC0);
        write_address(chip, core1 + 0x1C0 + 0xC * follower, sound_at);
        chip.write(core1 + 0x180, 1 << follower);
        chip.write(core1 + 0x1A0, static_cast<std::uint16_t>(1 | 1 << follower));
        run_samples(chip, 100);
        CHECK(read_address(chip, core1 + 0x1C8) == sound_at + 3 * 8);
        CHECK(read_address(chip, play_address) == sound_at + (follower == 1 ? 5 : 3) * 8);
    }
}

void noise_replaces_the_sound() {
    Spu2 chip;
    chip.write(core1 + 0x19A, 0x3F00); // first, because a new rate counts only when the running wait is over
    put_blocks(chip, {flat_block(7, 0)});
    open_voice(chip);
    key_on(chip);
    run_samples(chip, 100);
    CHECK(silent(chip.take_output()));
    chip.write(core1 + 0x184, 1);
    run_samples(chip, 1000);
    const std::vector<std::int16_t> output = chip.take_output();
    CHECK(*std::ranges::max_element(output) > 0x4000);
    CHECK(*std::ranges::min_element(output) < -0x4000);
}

void set_up_echo(Spu2& chip) {
    write_address(chip, core1 + 0x2E0, 0xF0000);
    chip.write(core1 + 0x33C, 0xF);
    write_address(chip, core1 + 0x2E4 + 2 * 4, 0x100); // where the reflection of the left side is written
    write_address(chip, core1 + 0x2E4 + 4 * 4, 0x080); // the echo reads it 0x80 steps later
    write_address(chip, core1 + 0x2E4 + 18 * 4, 0x200); // the two all-pass filters only hold it up a little
    write_address(chip, core1 + 0x2E4 + 20 * 4, 0x210);
    write_address(chip, core1 + 0x2E4 + 0 * 4, 4);
    write_address(chip, core1 + 0x2E4 + 1 * 4, 4);
    chip.write(volumes1 + 0x14, 0x7FFF);               // reflection
    chip.write(volumes1 + 0x16, 0x7FFF);               // echo
    chip.write(volumes1 + 0x24, 0x7FFF);               // input left
    chip.write(volumes1 + 4, 0x7FFF);
    chip.write(core1 + 0x18C, 1);
    chip.write(core1 + 0x198, 0x200); // the voice reaches the reverb only
}

void reverb_without_input_is_silent() {
    Spu2 chip;
    chip.write(volumes1, 0x3FFF);
    set_up_echo(chip);
    chip.write(core1 + 0x19A, 0x80);
    run_samples(chip, 5000);
    CHECK(silent(chip.take_output()));
}

void reverb_answers_later() {
    for (const bool writes : {true, false}) {
        Spu2 chip;
        put_blocks(chip, {flat_block(7)});
        open_voice(chip);
        set_up_echo(chip);
        chip.write(core1 + 0x19A, writes ? 0x80 : 0);
        key_on(chip);
        run_samples(chip, 240);
        CHECK(silent(chip.take_output()));
        run_samples(chip, 200);
        CHECK(silent(chip.take_output()) == !writes);
    }
}

// Blocks of sound input in which every sample tells its block, its side and its number.
std::int16_t input_sample(std::uint32_t block, bool right, std::uint32_t number) {
    return static_cast<std::int16_t>((block * 0x400 + 0x200 * right + number) * (right ? -2 : 2));
}

std::vector<std::uint8_t> input_block(std::uint32_t block) {
    std::vector<std::uint8_t> data;
    for (const bool right : {false, true}) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            const auto value = static_cast<std::uint16_t>(input_sample(block, right, i));
            data.push_back(static_cast<std::uint8_t>(value));
            data.push_back(static_cast<std::uint8_t>(value >> 8));
        }
    }
    return data;
}

// The core whose output is compared gets every volume at -1 times, which is the only one without rounding.
void open_input(Spu2& chip, unsigned core) {
    const std::uint32_t volumes = core ? volumes1 : volumes0;
    chip.write(volumes + 0xC, 0x8000);
    chip.write(volumes + 0xE, 0x8000);
    chip.write(volumes, 0x4000);
    chip.write(volumes + 2, 0x4000);
    chip.write(core * core1 + 0x198, 0x0C0);
    if (core == 0) {
        chip.write(volumes1 + 0x8, 0x8000);
        chip.write(volumes1 + 0xA, 0x8000);
        chip.write(volumes1, 0x4000);
        chip.write(volumes1 + 2, 0x4000);
        chip.write(core1 + 0x198, 0x00C);
    }
    chip.write(core * core1 + 0x1B0, static_cast<std::uint16_t>(1u << core));
}

void input_plays_every_sample_in_order() {
    for (const unsigned core : {0u, 1u}) {
        Spu2 chip;
        run_samples(chip, 100); // the half that plays now ends in 156 samples
        open_input(chip, core);
        (void)chip.take_output();
        std::uint32_t given = 0;
        chip.feed(core, input_block(given++));
        CHECK(chip.input_consumed(core) == 0x400); // the first one goes in at once
        const std::uint32_t area = 0x2000 + core * 0x400;
        CHECK(static_cast<std::int16_t>(chip.memory(area + 0x100)) == input_sample(0, false, 0));
        CHECK(static_cast<std::int16_t>(chip.memory(area + 0x3FF)) == input_sample(0, true, 255));
        chip.feed(core, input_block(given++));
        CHECK(chip.input_consumed(core) == 0x400);
        CHECK(chip.input_waiting(core) == 0x400);
        // As an owner does it: a new block whenever the chip has taken one.
        while (given < 8) {
            const std::uint64_t time = chip.next_input_time();
            chip.run_to(time - 1);
            CHECK(chip.input_consumed(core) == (given - 1) * 0x400);
            chip.run_to(time);
            CHECK(chip.input_consumed(core) == given * 0x400);
            chip.feed(core, input_block(given++));
        }
        CHECK(chip.input_consumed(core ^ 1) == 0);
        const std::vector<std::int16_t> output = chip.take_output();
        CHECK(output.size() == 2 * (156 + 5 * 256));
        CHECK(silent({output.begin(), output.begin() + 2 * 156}));
        for (std::uint32_t i = 0; i < 5 * 256; ++i) {
            CHECK(output[2 * (156 + i)] == input_sample(i / 256, false, i % 256));
            CHECK(output[2 * (156 + i) + 1] == input_sample(i / 256, true, i % 256));
        }
    }
}

void input_waits_for_a_whole_block() {
    Spu2 chip;
    open_input(chip, 0);
    const std::vector<std::uint8_t> block = input_block(3);
    chip.feed(0, std::span(block).first(0x3FF));
    CHECK(chip.input_consumed(0) == 0);
    run_samples(chip, 10);
    chip.feed(0, std::span(block).last(1));
    CHECK(chip.input_consumed(0) == 0x400);
    CHECK(chip.input_waiting(0) == 0);
}

void late_input_repeats_the_old_half() {
    Spu2 chip;
    open_input(chip, 1);
    chip.feed(1, input_block(1));
    run_samples(chip, 256);
    (void)chip.take_output();
    run_samples(chip, 1024);
    const std::vector<std::int16_t> output = chip.take_output();
    CHECK(output[0] == input_sample(1, false, 0));
    CHECK(output[2 * 256] == 0); // this half never got anything
    CHECK(output[2 * 512] == input_sample(1, false, 0));
}

void input_obeys_mixer_and_control() {
    Spu2 chip;
    open_input(chip, 1);
    chip.write(core1 + 0x198, 0xF3F); // everything but the input's way to the dry mix
    for (std::uint32_t i = 1; i < 5; ++i) chip.feed(1, input_block(i));
    run_samples(chip, 600);
    CHECK(silent(chip.take_output()));
    chip.write(core1 + 0x198, 0x080);
    run_samples(chip, 10);
    std::vector<std::int16_t> output = chip.take_output();
    CHECK(output[4] != 0);
    CHECK(output[5] == 0);
    chip.write(core1 + 0x1B0, 0);
    CHECK(chip.input_waiting(1) == 0);
    run_samples(chip, 600);
    CHECK(silent(chip.take_output()));
    CHECK(chip.read(core1 + 0x1B0) == 0);
    CHECK(throws([&] { chip.feed(1, input_block(0)); }));
    // A new stream does not start with what the old one left.
    chip.write(core1 + 0x1B0, 2);
    run_samples(chip, 600);
    CHECK(silent(chip.take_output()));
}

struct Test {
    std::string_view name;
    void (*run)();
};
constexpr Test tests[] = {
    {"registers keep what is written", registers_keep_what_is_written},
    {"volumes show their level", volumes_show_their_level},
    {"silent voices go on sweeping", silent_voices_go_on_sweeping},
    {"status bits stay until written", status_bits_stay_until_written},
    {"unknown features stop", unknown_features_stop},
    {"time makes samples", time_makes_samples},
    {"transfers move the address", transfers_move_the_address},
    {"voice plays a block", voice_plays_a_block},
    {"core 0 is heard through core 1", core0_is_heard_through_core1},
    {"envelope walks through its phases", envelope_walks_through_its_phases},
    {"key-off releases", key_off_releases},
    {"end without loop stops the voice", end_without_loop_stops_the_voice},
    {"loop and play address", loop_and_play_address},
    {"pitch sets the speed", pitch_sets_the_speed},
    {"pitch follows the voice before", pitch_follows_the_voice_before},
    {"noise replaces the sound", noise_replaces_the_sound},
    {"reverb without input is silent", reverb_without_input_is_silent},
    {"reverb answers later", reverb_answers_later},
    {"input plays every sample in order", input_plays_every_sample_in_order},
    {"input waits for a whole block", input_waits_for_a_whole_block},
    {"late input repeats the old half", late_input_repeats_the_old_half},
    {"input obeys mixer and control", input_obeys_mixer_and_control},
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
