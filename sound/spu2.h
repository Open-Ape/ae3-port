// The sound chip (SPU2): the registers of its two cores, its 2 MB of sound memory and 24 voices per core.
//
// The owner moves time forward with run_to and then reads or writes. Every 768 cycles of the 36.864 MHz clock make one
// stereo sample (48 kHz). For a sample each voice decodes its ADPCM data, is resampled by its pitch through the 4-point
// Gaussian filter, shaped by its envelope and two volumes, and added to its core. Core 0 plays into core 1, and what
// core 1 gives out is the result.
//
// Addresses in sound memory count halfwords, also in the registers: a high register holds bits 16 to 19, the next one
// bits 0 to 15. An ADPCM block has 8 halfwords and holds 28 samples; its second byte holds the flags (1 the sound ends
// here, 2 go on at the loop address, 4 the loop address is here).
//
// Where the rules come from:
// - ADPCM, Gaussian filter, pitch counter, envelope, volume sweep, noise and reverb: psx-spx, "Sound Processing Unit".
//   The voices and the reverb of the SPU2 are those of the PlayStation's SPU, with longer addresses. All of this gives
//   the same samples and register values, bit for bit, as the chip in ps2xIOP (tests/chip_against_reference.cpp).
// - Input of sound data (AutoDMA) and reading out of sound memory: from documentation only. The chip in ps2xIOP
//   does not have them, so they are NOT compared with anything. The sources stand at the rules in spu2.cpp.
//
// Not here:
// - The chip's own interrupt (IRQA, ATTR bit 6) and ADMAS with the bit of the other core: write() throws.
// - The delay between key-on and the first sample: a voice starts with the next sample.
// - The areas in which the chip records its own output: that memory just keeps what was put there.
// - S/PDIF output and the mute bit (ATTR bit 14): the registers keep their value, and it changes nothing.
// - The time a transfer takes: write_memory, read_memory and feed happen at once. The status bits that belong to a
//   transfer are up to the owner (set_status).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sound {

class Spu2 {
public:
    static constexpr std::uint32_t register_bytes = 0x800;
    static constexpr std::uint32_t cycles_per_sample = 768;
    static constexpr std::uint32_t memory_bytes = 2 * 1024 * 1024;
    static constexpr std::uint32_t input_block_bytes = 0x400; // of sound input: 256 samples left, then 256 right

    Spu2();

    // Clears registers, memory, voices and output. Time stays, and the next sample is due a full sample from now.
    void reset();

    // Runs the samples that are due up to `cycle`. A cycle in the past changes nothing: time never goes back.
    void run_to(std::uint64_t cycle);
    [[nodiscard]] std::uint64_t now() const { return now_; }

    // `offset` is the physical address minus 0x1F900000. Bit 0 is ignored; an offset past the registers throws.
    [[nodiscard]] std::uint16_t read(std::uint32_t offset) const;
    void write(std::uint32_t offset, std::uint16_t value);

    // DMA between main memory and sound memory. It starts at the core's transfer address and leaves the address behind
    // the last halfword. An odd last byte is not written; an odd number of bytes cannot be read.
    void write_memory(unsigned core, std::span<const std::uint8_t> data);
    [[nodiscard]] std::vector<std::uint8_t> read_memory(unsigned core, std::uint32_t bytes);
    [[nodiscard]] std::uint16_t memory(std::uint32_t halfword_address) const;

    // Sets bits in the core's status register (0x344). Only writing the register clears them.
    void set_status(unsigned core, std::uint16_t bits);

    // Sound input (AutoDMA), possible while the core's bit is set in its ADMAS register. The data waits here until the
    // chip takes a block of input_block_bytes: the first at once, then one every 256 samples. Clearing ADMAS drops what
    // still waits. A block that was taken is one whose DMA is finished, not one that has been heard. To learn of it on
    // time, run to next_input_time() and look at input_consumed().
    void feed(unsigned core, std::span<const std::uint8_t> data);
    [[nodiscard]] std::uint32_t input_consumed(unsigned core) const; // bytes taken since reset, modulo 2^32
    [[nodiscard]] std::uint32_t input_waiting(unsigned core) const;  // bytes given and not yet taken
    [[nodiscard]] std::uint64_t next_input_time() const; // the next cycle at which the chip asks for a block

    // The samples made since the last call: left, right, left, right. They pile up until somebody takes them.
    [[nodiscard]] std::vector<std::int16_t> take_output();

private:
    static constexpr unsigned core_count = 2;
    static constexpr unsigned voice_count = 24;
    static constexpr std::uint32_t samples_per_block = 28;

    enum class Phase : std::uint8_t { off, attack, decay, sustain, release };

    // Fixed, or moving by itself (a sweep) when bit 15 of the register is set.
    struct Volume {
        std::uint16_t control = 0;
        std::int32_t level = 0;
        std::uint32_t counter = 0;
    };

    struct Voice {
        std::uint32_t start = 0;   // SSA
        std::uint32_t loop = 0;    // LSAX
        std::uint32_t current = 0; // NAX, the block that plays
        std::uint16_t pitch = 0;   // 0x1000 is 48 kHz
        bool active = false;
        bool must_decode = false;
        std::uint32_t position = 0; // in the block: from bit 12 the sample, bits 4 to 11 the place between two samples
        std::array<std::int16_t, 3 + samples_per_block> samples{}; // the first three are the end of the block before
        std::int32_t previous1 = 0;                                // the last two samples decoded, for the prediction
        std::int32_t previous2 = 0;
        Phase phase = Phase::off;
        std::int32_t envelope = 0;
        std::uint32_t envelope_counter = 0;
        std::uint16_t adsr1 = 0;
        std::uint16_t adsr2 = 0;
        Volume left;
        Volume right;
    };

    struct Reverb {
        std::uint32_t position = 0; // in the effect area; moves on every second sample
        bool right = false;         // the side that this sample computes
        std::uint32_t newest = 0;   // where this sample goes in the histories below
        std::array<std::array<std::int16_t, 64>, 2> input{};
        std::array<std::array<std::int16_t, 64>, 2> output{};
    };

    struct Input {
        std::vector<std::uint8_t> waiting;
        std::uint32_t consumed = 0;
        bool wants_block = false;     // the half that does not play has no new data yet
        std::array<bool, 2> filled{}; // the halves that got data since ADMAS was set
    };

    struct Core {
        std::array<Voice, voice_count> voices{};
        std::uint32_t playing = 0;  // one bit for each voice that is active
        std::uint32_t sweeping = 0; // and for each with a volume that moves by itself
        std::uint32_t ended = 0; // ENDX
        Volume left;
        Volume right;
        std::int32_t noise_timer = 0;
        std::uint16_t noise_level = 1;
        Reverb reverb;
        Input input;
    };

    struct Stereo {
        std::int32_t left = 0;
        std::int32_t right = 0;
    };

    [[nodiscard]] std::uint16_t core_register(unsigned core, std::uint32_t offset) const;
    [[nodiscard]] std::uint32_t voice_bits(unsigned core, std::uint32_t offset) const;
    [[nodiscard]] std::uint32_t address_register(unsigned core, std::uint32_t offset) const;
    [[nodiscard]] std::int32_t mix_volume(unsigned core, std::uint32_t field) const;
    void set_transfer_address(unsigned core, std::uint32_t address);
    [[nodiscard]] std::uint8_t block_flags(std::uint32_t address) const;

    void write_voice(unsigned core, std::uint32_t offset, std::uint16_t value);
    void write_voice_address(unsigned core, std::uint32_t offset, std::uint16_t value);
    void write_input_control(unsigned core, std::uint16_t value);
    static void set_volume(Volume& volume, std::uint16_t value);
    void key_on(unsigned core, std::uint32_t voices);
    void key_off(unsigned core, std::uint32_t voices);

    void run_sample();
    [[nodiscard]] Stereo mix(unsigned number, Stereo external);
    [[nodiscard]] std::int32_t run_voice(unsigned number, unsigned voice_number, std::int32_t modulation, bool noise);
    void decode_block(Voice& voice) const;
    void finish_block(Core& core, unsigned number) const;
    static void move_volume(Volume& volume);
    static void move_envelope(Voice& voice);
    void run_noise(unsigned number);
    [[nodiscard]] Stereo run_reverb(unsigned number, Stereo input);
    [[nodiscard]] std::int32_t reverb_sample(unsigned number, unsigned side, std::uint32_t start, std::uint32_t size);

    [[nodiscard]] bool input_enabled(unsigned core) const;
    void take_input_block(unsigned core);
    [[nodiscard]] Stereo read_input(unsigned core) const;

    std::vector<std::uint16_t> registers_;
    std::vector<std::uint16_t> memory_;
    std::array<Core, core_count> cores_{};
    std::uint64_t now_ = 0;
    std::uint64_t last_sample_ = 0;    // the cycle up to which samples were made
    std::uint32_t input_position_ = 0; // in the input areas, 0 to 511; both cores share it
    std::vector<std::int16_t> output_;
};

} // namespace sound
