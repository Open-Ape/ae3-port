#include "spu2.h"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <string>

namespace sound {
namespace {

#include "spu2_gauss.inc"

constexpr std::uint32_t memory_halfwords = Spu2::memory_bytes / 2;
constexpr std::uint32_t address_mask = memory_halfwords - 1;
constexpr std::uint32_t halfwords_per_block = 8;

// Registers of one core. Core 1 has the same ones 0x400 bytes further.
constexpr std::uint32_t core_stride = 0x400;
enum Register : std::uint32_t {
    voice_end = 0x180, // before it, 16 bytes for each voice
    pitch_modulation = 0x180,
    noise_voices = 0x184,
    dry_left = 0x188,
    wet_left = 0x18C,
    dry_right = 0x190,
    wet_right = 0x194,
    mixer = 0x198,      // MMIX
    attributes = 0x19A, // ATTR
    key_on_low = 0x1A0,
    key_on_high = 0x1A2,
    key_off_low = 0x1A4,
    key_off_high = 0x1A6,
    transfer_address = 0x1A8,
    transfer_data = 0x1AC,
    input_control = 0x1B0, // ADMAS
    voice_address = 0x1C0, // 12 bytes for each voice: start, loop, current
    voice_address_end = 0x2E0,
    effect_start = 0x2E0, // ESA
    reverb_addresses = 0x2E4,
    effect_end = 0x33C, // EEA, only its high half: the low one counts as 0xFFFF
    ended_low = 0x340,
    ended_high = 0x342,
    status = 0x344,
};
constexpr std::uint32_t voice_stride = 0x10;
constexpr std::uint32_t voice_address_stride = 12;

enum VoiceField : std::uint32_t {
    voice_left = 0,
    voice_right = 2,
    voice_pitch = 4,
    voice_adsr1 = 6,
    voice_adsr2 = 8,
    voice_envelope = 10,
    voice_left_now = 12,
    voice_right_now = 14,
};

// The volumes of the cores lie behind the other registers, first those of core 0, then those of core 1.
constexpr std::uint32_t volume_base = 0x760;
constexpr std::uint32_t volume_stride = 0x28;
constexpr std::uint32_t volume_end = volume_base + 2 * volume_stride;
enum VolumeField : std::uint32_t {
    master_left = 0x0,
    master_right = 0x2,
    effect_left = 0x4, // EVOL, the output of the reverb
    effect_right = 0x6,
    external_left = 0x8, // AVOL, core 0 as heard by core 1
    external_right = 0xA,
    input_left = 0xC, // BVOL, the sound input
    input_right = 0xE,
    master_left_now = 0x10,
    master_right_now = 0x12,
    reverb_volumes = 0x14,
};

// Bits of MMIX: which source reaches the core's dry mix and which its reverb. The four of the sound input are from
// PCSX2 (write to REG_P_MMIX: DryGate.InpL and InpR, WetGate.InpL and InpR).
enum MixerBit : std::uint16_t {
    voices_dry_left = 0x800,
    voices_dry_right = 0x400,
    voices_wet_left = 0x200,
    voices_wet_right = 0x100,
    input_dry_left = 0x080,
    input_dry_right = 0x040,
    input_wet_left = 0x020,
    input_wet_right = 0x010,
    external_dry_left = 0x008,
    external_dry_right = 0x004,
    external_wet_left = 0x002,
    external_wet_right = 0x001,
};

constexpr std::uint16_t attribute_interrupt = 0x40;
constexpr std::uint16_t attribute_reverb_writes = 0x80;

constexpr std::uint8_t flag_end = 1;
constexpr std::uint8_t flag_repeat = 2;
constexpr std::uint8_t flag_loop_start = 4;

// The addresses and volumes of the reverb in the order of their registers, with the names of psx-spx.
enum ReverbAddress : std::uint32_t {
    dAPF1, dAPF2, mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF,
    mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2,
};
enum ReverbVolume : std::uint32_t { vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2, vLIN, vRIN };

// The filter between the full rate and the half rate of the reverb (psx-spx, "Reverb Buffer Resampling").
constexpr std::int32_t resampling[39] = {
    -0x0001, 0, 0x0002, 0, -0x000A, 0, 0x0023, 0, -0x0067, 0, 0x010A, 0, -0x0268, 0, 0x0534, 0, -0x0B90, 0, 0x2806,
    0x4000,
    0x2806, 0, -0x0B90, 0, 0x0534, 0, -0x0268, 0, 0x010A, 0, -0x0067, 0, 0x0023, 0, -0x000A, 0, 0x0002, 0, -0x0001,
};

// What ADPCM predicts from the last sample and the one before it, in 1/64.
constexpr std::int32_t prediction1[5] = {0, 60, 115, 98, 122};
constexpr std::int32_t prediction2[5] = {0, 0, -52, -55, -60};

// The input areas: each core has 512 halfwords for the left side and behind them 512 for the right one, both split into
// two halves (PCSX2, V_Core::ReadInput: left at 0x2000 + core * 0x400, right 0x200 behind it).
constexpr std::uint32_t input_area = 0x2000;
constexpr std::uint32_t input_area_stride = 0x400;
constexpr std::uint32_t input_right_side = 0x200;
constexpr std::uint32_t input_half = 0x100;

constexpr std::int32_t clamp16(std::int32_t value) { return std::clamp(value, -0x8000, 0x7FFF); }

// Strange volumes push the reverb past 32 bits. The product wraps, as it does in the chip of ps2xIOP.
constexpr std::int32_t scale(std::int32_t value, std::int32_t factor) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(value) * static_cast<std::uint32_t>(factor)) >> 15;
}

constexpr std::uint16_t high_half(std::uint32_t value) { return static_cast<std::uint16_t>(value >> 16); }
constexpr std::uint16_t low_half(std::uint32_t value) { return static_cast<std::uint16_t>(value); }
constexpr std::uint16_t as_register(std::int32_t value) { return static_cast<std::uint16_t>(value); }

unsigned checked_core(unsigned core) {
    if (core > 1) throw std::runtime_error("SPU2: there is no core " + std::to_string(core));
    return core;
}

std::uint32_t checked_offset(std::uint32_t offset) {
    if (offset >= Spu2::register_bytes)
        throw std::runtime_error("SPU2: there is no register at offset " + std::to_string(offset));
    return offset & ~1u;
}

// How a level moves. The envelope and the volume sweeps share it.
struct Ramp {
    std::uint32_t rate; // 0 to 127, high is slow
    bool exponential;
    bool decreasing;
    bool negative; // the sweep works on an inverted level
    bool never;    // this rate stands still
};

void move_level(std::int32_t& level, std::uint32_t& counter, const Ramp& ramp) {
    const auto shift = static_cast<std::int32_t>(ramp.rate >> 2);
    std::int32_t step = 7 - static_cast<std::int32_t>(ramp.rate & 3);
    if (ramp.decreasing != ramp.negative) step = ~step; // 7, 6, 5, 4 become -8, -7, -6, -5
    step *= 1 << std::max(0, 11 - shift);
    std::uint32_t increment = 0x8000u >> std::max(0, shift - 11);
    if (ramp.exponential && !ramp.decreasing && level > 0x6000) {
        // An exponential rise goes on at a quarter of its speed from here.
        if (shift < 10) {
            step >>= 2;
        } else if (shift >= 11) {
            increment >>= 2;
        } else {
            step >>= 1;
            increment >>= 1;
        }
    } else if (ramp.exponential && ramp.decreasing) {
        step = (step * level) >> 15;
    }
    if (!ramp.never) increment = std::max(increment, 1u);

    counter += increment;
    if ((counter & 0x8000) == 0) return;
    counter = 0;

    level += step;
    if (!ramp.decreasing) {
        level = clamp16(level);
    } else if (ramp.negative) {
        level = std::clamp(level, -0x8000, 0);
    } else {
        level = std::max(level, 0);
    }
}

} // namespace

Spu2::Spu2() : registers_(register_bytes / 2), memory_(memory_halfwords) {}

void Spu2::reset() {
    std::ranges::fill(registers_, std::uint16_t{0});
    std::ranges::fill(memory_, std::uint16_t{0});
    for (Core& core : cores_) core = Core{};
    last_sample_ = now_;
    input_position_ = 0;
    output_.clear();
}

void Spu2::run_to(std::uint64_t cycle) {
    now_ = std::max(now_, cycle);
    while (now_ - last_sample_ >= cycles_per_sample) {
        last_sample_ += cycles_per_sample;
        run_sample();
    }
}

std::uint16_t Spu2::core_register(unsigned core, std::uint32_t offset) const {
    return registers_[(core * core_stride + offset) / 2];
}

// One bit for each voice, voices 0 to 15 in the first register.
std::uint32_t Spu2::voice_bits(unsigned core, std::uint32_t offset) const {
    return core_register(core, offset) | static_cast<std::uint32_t>(core_register(core, offset + 2)) << 16;
}

std::uint32_t Spu2::address_register(unsigned core, std::uint32_t offset) const {
    return (static_cast<std::uint32_t>(core_register(core, offset)) << 16 | core_register(core, offset + 2)) &
           address_mask;
}

// These volumes are plain signed numbers, 0x7FFF is full. Those of the voices and the master have a sweep mode.
std::int32_t Spu2::mix_volume(unsigned core, std::uint32_t field) const {
    return static_cast<std::int16_t>(registers_[(volume_base + core * volume_stride + field) / 2]);
}

void Spu2::set_transfer_address(unsigned core, std::uint32_t address) {
    const std::uint32_t at = (core * core_stride + transfer_address) / 2;
    registers_[at] = high_half(address & address_mask);
    registers_[at + 1] = low_half(address);
}

std::uint8_t Spu2::block_flags(std::uint32_t address) const {
    return static_cast<std::uint8_t>(memory_[address & address_mask] >> 8);
}

std::uint16_t Spu2::read(std::uint32_t address) const {
    address = checked_offset(address);
    if (address >= volume_base && address < volume_end) {
        const Core& core = cores_[(address - volume_base) / volume_stride];
        switch ((address - volume_base) % volume_stride) {
        case master_left_now: return as_register(core.left.level);
        case master_right_now: return as_register(core.right.level);
        default: return registers_[address / 2];
        }
    }

    const Core& core = cores_[address / core_stride];
    const std::uint32_t offset = address % core_stride;
    if (offset < voice_end) {
        const Voice& voice = core.voices[offset / voice_stride];
        switch (offset % voice_stride) {
        case voice_envelope: return as_register(voice.envelope);
        case voice_left_now: return as_register(voice.left.level);
        case voice_right_now: return as_register(voice.right.level);
        default: return registers_[address / 2];
        }
    }
    if (offset >= voice_address && offset < voice_address_end) {
        const Voice& voice = core.voices[(offset - voice_address) / voice_address_stride];
        switch ((offset - voice_address) % voice_address_stride) {
        case 4: return high_half(voice.loop); // moves on with the loop starts that a voice meets
        case 6: return low_half(voice.loop);
        case 8: return high_half(voice.current);
        case 10: return low_half(voice.current);
        default: return registers_[address / 2];
        }
    }
    if (offset == ended_low) return low_half(core.ended);
    if (offset == ended_high) return high_half(core.ended);
    return registers_[address / 2];
}

void Spu2::write(std::uint32_t address, std::uint16_t value) {
    address = checked_offset(address);
    if (address >= volume_base && address < volume_end) {
        registers_[address / 2] = value;
        Core& core = cores_[(address - volume_base) / volume_stride];
        const std::uint32_t field = (address - volume_base) % volume_stride;
        if (field == master_left) set_volume(core.left, value);
        if (field == master_right) set_volume(core.right, value);
        return;
    }

    const unsigned core = address / core_stride;
    const std::uint32_t offset = address % core_stride;
    if (offset < voice_end) return write_voice(core, offset, value);
    if (offset >= voice_address && offset < voice_address_end) return write_voice_address(core, offset, value);

    switch (offset) {
    case transfer_data: {
        // Transfer by hand: the register itself keeps nothing.
        const std::uint32_t to = address_register(core, transfer_address);
        memory_[to] = value;
        set_transfer_address(core, to + 1);
        return;
    }
    case attributes:
        if (value & attribute_interrupt)
            throw std::runtime_error("SPU2: the interrupt at an address (IRQA, ATTR bit 6) is not there");
        break;
    case input_control: write_input_control(core, value); break;
    case key_on_low: key_on(core, value); break;
    case key_on_high: key_on(core, (value & 0xFFu) << 16); break;
    case key_off_low: key_off(core, value); break;
    case key_off_high: key_off(core, (value & 0xFFu) << 16); break;
    case effect_start:
    case effect_start + 2: cores_[core].reverb.position = 0; break; // the reverb starts again at the new place
    default: break;
    }
    registers_[address / 2] = value;
}

void Spu2::write_voice(unsigned core, std::uint32_t offset, std::uint16_t value) {
    registers_[(core * core_stride + offset) / 2] = value;
    Voice& voice = cores_[core].voices[offset / voice_stride];
    switch (offset % voice_stride) {
    case voice_left:
    case voice_right: {
        set_volume(offset % voice_stride == voice_left ? voice.left : voice.right, value);
        const std::uint32_t bit = 1u << (offset / voice_stride);
        const bool moves = (voice.left.control | voice.right.control) & 0x8000;
        cores_[core].sweeping = moves ? cores_[core].sweeping | bit : cores_[core].sweeping & ~bit;
        break;
    }
    case voice_pitch: voice.pitch = value; break;
    case voice_adsr1: voice.adsr1 = value; break;
    case voice_adsr2: voice.adsr2 = value; break;
    case voice_envelope: voice.envelope = static_cast<std::int16_t>(value); break;
    default: break;
    }
}

void Spu2::write_voice_address(unsigned core, std::uint32_t offset, std::uint16_t value) {
    registers_[(core * core_stride + offset) / 2] = value;
    Voice& voice = cores_[core].voices[(offset - voice_address) / voice_address_stride];
    const std::uint32_t field = (offset - voice_address) % voice_address_stride;
    // Each half counts at once, together with what the other register was last written with.
    const std::uint32_t written = address_register(core, offset - (field & 2));
    if (field < 4) {
        voice.start = written;
    } else if (field < 8) {
        voice.loop = written;
    } else {
        voice.current = written;
        voice.position = 0;
        voice.must_decode = true;
    }
}

void Spu2::set_volume(Volume& volume, std::uint16_t value) {
    volume.control = value;
    // Bits 0 to 14 are half of a fixed volume. A sweep starts from the level that is there.
    if ((value & 0x8000) == 0) volume.level = static_cast<std::int16_t>(value << 1);
}

void Spu2::move_volume(Volume& volume) {
    if ((volume.control & 0x8000) == 0) return;
    const std::uint32_t rate = volume.control & 0x7F;
    move_level(volume.level, volume.counter,
               {rate, (volume.control & 0x4000) != 0, (volume.control & 0x2000) != 0, (volume.control & 0x1000) != 0,
                rate == 0x7F});
}

void Spu2::key_on(unsigned core, std::uint32_t voices) {
    for (unsigned number = 0; number < voice_count; ++number) {
        if ((voices >> number & 1) == 0) continue;
        Voice& voice = cores_[core].voices[number];
        voice.active = true;
        cores_[core].playing |= 1u << number;
        voice.current = voice.start;
        voice.position = 0;
        voice.must_decode = true;
        voice.samples.fill(0);
        voice.previous1 = 0;
        voice.previous2 = 0;
        voice.phase = Phase::attack;
        voice.envelope = 0;
        voice.envelope_counter = 0;
        cores_[core].ended &= ~(1u << number);
        if (block_flags(voice.current) & flag_loop_start) voice.loop = voice.current;
    }
}

void Spu2::key_off(unsigned core, std::uint32_t voices) {
    for (unsigned number = 0; number < voice_count; ++number) {
        Voice& voice = cores_[core].voices[number];
        if ((voices >> number & 1) == 0 || !voice.active || voice.phase == Phase::release) continue;
        // The voice goes on until its envelope has come down to zero.
        voice.phase = Phase::release;
        voice.envelope_counter = 0;
    }
}

void Spu2::write_memory(unsigned core, std::span<const std::uint8_t> data) {
    std::uint32_t to = address_register(checked_core(core), transfer_address);
    for (std::size_t i = 0; i + 1 < data.size(); i += 2) {
        memory_[to] = static_cast<std::uint16_t>(data[i] | data[i + 1] << 8);
        to = (to + 1) & address_mask;
    }
    set_transfer_address(core, to);
}

// The transfer address serves both directions (ps2sdk, libsd: sceSdVoiceTrans sets it for both).
std::vector<std::uint8_t> Spu2::read_memory(unsigned core, std::uint32_t bytes) {
    checked_core(core);
    if (bytes & 1) throw std::runtime_error("SPU2: cannot read half a halfword out of sound memory");
    std::uint32_t from = address_register(core, transfer_address);
    std::vector<std::uint8_t> data(bytes);
    for (std::size_t i = 0; i < data.size(); i += 2) {
        data[i] = static_cast<std::uint8_t>(memory_[from]);
        data[i + 1] = static_cast<std::uint8_t>(memory_[from] >> 8);
        from = (from + 1) & address_mask;
    }
    set_transfer_address(core, from);
    return data;
}

std::uint16_t Spu2::memory(std::uint32_t halfword_address) const { return memory_[halfword_address & address_mask]; }

void Spu2::set_status(unsigned core, std::uint16_t bits) {
    registers_[(checked_core(core) * core_stride + status) / 2] |= bits;
}

std::vector<std::int16_t> Spu2::take_output() {
    std::vector<std::int16_t> taken;
    taken.swap(output_);
    return taken;
}

// ---- Sound input. Its rules are from documentation; the chip of ps2xIOP has nothing to compare them with. ----

// ADMAS has bit 0 for core 0 and bit 1 for core 1 (ps2sdk, libsd, BlockTransWrite: ADMAS = 1 << core).
bool Spu2::input_enabled(unsigned core) const { return (core_register(core, input_control) >> core & 1) != 0; }

void Spu2::write_input_control(unsigned core, std::uint16_t value) {
    if (value & 3 & ~(1u << core))
        throw std::runtime_error("SPU2: ADMAS of core " + std::to_string(core) + " with the bit of the other core");
    const bool enable = (value >> core & 1) != 0;
    if (enable == input_enabled(core)) return;
    Input& input = cores_[core].input;
    // Switching off ends the transfer (PCSX2, write to REG_S_ADMAS: it drops a running AutoDMA).
    input.waiting.clear();
    input.filled = {};
    // Switching on asks for a first block at once, into the half that does not play (PCSX2, StartADMAWrite).
    input.wants_block = enable;
}

void Spu2::feed(unsigned core, std::span<const std::uint8_t> data) {
    if (!input_enabled(checked_core(core)))
        throw std::runtime_error("SPU2: sound input for core " + std::to_string(core) + " while its ADMAS bit is off");
    Input& input = cores_[core].input;
    input.waiting.insert(input.waiting.end(), data.begin(), data.end());
    take_input_block(core);
}

std::uint32_t Spu2::input_consumed(unsigned core) const { return cores_[checked_core(core)].input.consumed; }

std::uint32_t Spu2::input_waiting(unsigned core) const {
    return static_cast<std::uint32_t>(cores_[checked_core(core)].input.waiting.size());
}

std::uint64_t Spu2::next_input_time() const {
    return last_sample_ + std::uint64_t{input_half - input_position_ % input_half} * cycles_per_sample;
}

// A block is 256 samples of the left side and then 256 of the right one (ps2sdk, audsrv: 512 bytes of each side in turn
// in the ring buffer of sceSdBlockTrans; PCSX2, AutoDMAReadBuffer: copies 0x100 halfwords to each side).
void Spu2::take_input_block(unsigned core) {
    Input& input = cores_[core].input;
    if (!input.wants_block || input.waiting.size() < input_block_bytes) return;
    const std::uint32_t half = (input_position_ / input_half) ^ 1;
    const std::uint32_t left = input_area + core * input_area_stride + half * input_half;
    const auto sample = [&input](std::uint32_t number) {
        return static_cast<std::uint16_t>(input.waiting[2 * number] | input.waiting[2 * number + 1] << 8);
    };
    for (std::uint32_t i = 0; i < input_half; ++i) {
        memory_[left + i] = sample(i);
        memory_[left + input_right_side + i] = sample(input_half + i);
    }
    input.waiting.erase(input.waiting.begin(), input.waiting.begin() + input_block_bytes);
    input.consumed += input_block_bytes;
    input.filled[half] = true;
    input.wants_block = false;
}

// The chip plays the areas in a circle, one halfword a sample (PCSX2, ReadInput). When data comes late, the old half
// therefore plays again. That a half is silent until its first block is there is a decision made here: no source says
// what is heard of the data that an earlier stream left in it.
Spu2::Stereo Spu2::read_input(unsigned core) const {
    if (!input_enabled(core) || !cores_[core].input.filled[input_position_ / input_half]) return {};
    const std::uint32_t at = input_area + core * input_area_stride + input_position_;
    const std::int32_t left = static_cast<std::int16_t>(memory_[at]);
    const std::int32_t right = static_cast<std::int16_t>(memory_[at + input_right_side]);
    // BVOL is a plain signed volume like AVOL (PCSX2, Mix: InpVol and ExtVol go through the same ApplyVolume).
    return {scale(left, mix_volume(core, input_left)), scale(right, mix_volume(core, input_right))};
}

// ---- One sample. ----

void Spu2::run_sample() {
    const Stereo result = mix(1, mix(0, {}));
    output_.push_back(static_cast<std::int16_t>(result.left));
    output_.push_back(static_cast<std::int16_t>(result.right));

    input_position_ = (input_position_ + 1) % (2 * input_half);
    if (input_position_ % input_half != 0) return;
    // A half has just been played to its end and is free for new data.
    for (unsigned core = 0; core < core_count; ++core) {
        cores_[core].input.wants_block = input_enabled(core);
        take_input_block(core);
    }
}

Spu2::Stereo Spu2::mix(unsigned number, Stereo external) {
    Core& core = cores_[number];
    run_noise(number);
    const std::uint32_t modulated = voice_bits(number, pitch_modulation) & ~1u; // no voice stands before voice 0
    const std::uint32_t noise = voice_bits(number, noise_voices);
    const std::uint32_t to_dry_left = voice_bits(number, dry_left);
    const std::uint32_t to_dry_right = voice_bits(number, dry_right);
    const std::uint32_t to_wet_left = voice_bits(number, wet_left);
    const std::uint32_t to_wet_right = voice_bits(number, wet_right);

    // The volumes of a silent voice still move if they have a sweep.
    for (std::uint32_t bits = core.sweeping; bits; bits &= bits - 1) {
        Voice& voice = core.voices[std::countr_zero(bits)];
        move_volume(voice.left);
        move_volume(voice.right);
    }

    Stereo dry, wet;
    std::int32_t previous = 0;
    unsigned next = 0;
    for (std::uint32_t bits = core.playing; bits; bits &= bits - 1) {
        const unsigned i = static_cast<unsigned>(std::countr_zero(bits));
        const std::uint32_t bit = 1u << i;
        Voice& voice = core.voices[i];
        if (i != next) previous = 0; // the voice before it is silent
        previous = run_voice(number, i, (modulated & bit) ? previous + 0x8000 : -1, (noise & bit) != 0);
        next = i + 1;
        if (!voice.active) core.playing &= ~bit;
        const std::int32_t left = scale(previous, voice.left.level);
        const std::int32_t right = scale(previous, voice.right.level);
        if (to_dry_left & bit) dry.left += left;
        if (to_dry_right & bit) dry.right += right;
        if (to_wet_left & bit) wet.left += left;
        if (to_wet_right & bit) wet.right += right;
    }

    move_volume(core.left);
    move_volume(core.right);
    const std::uint16_t gates = core_register(number, mixer);
    const auto gate = [gates](MixerBit bit, std::int32_t value) { return (gates & bit) ? value : 0; };
    dry = {gate(voices_dry_left, clamp16(dry.left)), gate(voices_dry_right, clamp16(dry.right))};
    wet = {gate(voices_wet_left, clamp16(wet.left)), gate(voices_wet_right, clamp16(wet.right))};

    const Stereo input = read_input(number);
    dry.left += gate(input_dry_left, input.left);
    dry.right += gate(input_dry_right, input.right);
    wet.left += gate(input_wet_left, input.left);
    wet.right += gate(input_wet_right, input.right);

    if (number == 1) {
        external = {scale(external.left, mix_volume(1, external_left)),
                    scale(external.right, mix_volume(1, external_right))};
        dry.left += gate(external_dry_left, external.left);
        dry.right += gate(external_dry_right, external.right);
        wet.left += gate(external_wet_left, external.left);
        wet.right += gate(external_wet_right, external.right);
    }

    const Stereo reverb = run_reverb(number, {clamp16(wet.left), clamp16(wet.right)});
    dry.left += scale(reverb.left, mix_volume(number, effect_left));
    dry.right += scale(reverb.right, mix_volume(number, effect_right));
    return {clamp16(scale(clamp16(dry.left), core.left.level)), clamp16(scale(clamp16(dry.right), core.right.level))};
}

// `modulation` is the output of the voice before, raised to 0 .. 0xFFFF, or negative for a pitch that nothing changes.
std::int32_t Spu2::run_voice(unsigned number, unsigned voice_number, std::int32_t modulation, bool noise) {
    Core& core = cores_[number];
    Voice& voice = core.voices[voice_number];
    if (voice.must_decode) decode_block(voice);

    std::int32_t sample = 0;
    if (noise) {
        sample = static_cast<std::int16_t>(core.noise_level);
    } else {
        const std::int16_t* const points = &voice.samples[voice.position >> 12];
        const std::uint32_t between = voice.position >> 4 & 0xFF;
        sample = (gauss_table[0x0FF - between] * points[0]) >> 15;
        sample += (gauss_table[0x1FF - between] * points[1]) >> 15;
        sample += (gauss_table[0x100 + between] * points[2]) >> 15;
        sample += (gauss_table[between] * points[3]) >> 15;
    }
    const std::int32_t result = scale(sample, voice.envelope);

    move_envelope(voice);
    if (!voice.active) return result;

    std::uint32_t step = voice.pitch;
    // Modulation takes the pitch as a signed number, so one above 0x7FFF turns around (psx-spx, "Pitch Modulation").
    if (modulation >= 0)
        step = static_cast<std::uint32_t>(scale(static_cast<std::int16_t>(voice.pitch), modulation)) & 0xFFFF;
    voice.position += step > 0x3FFF ? 0x4000 : step;
    constexpr std::uint32_t block_length = samples_per_block << 12;
    if (voice.position >= block_length) { // a step is at most four samples, so it never passes two blocks
        voice.position -= block_length;
        finish_block(core, voice_number);
        if (voice.active) decode_block(voice);
    }
    return result;
}

void Spu2::decode_block(Voice& voice) const {
    voice.must_decode = false;
    std::copy_n(voice.samples.end() - 3, 3, voice.samples.begin()); // the filter looks back three samples

    const std::uint16_t header = memory_[voice.current & address_mask];
    std::uint32_t shift = header & 0xF;
    if (shift > 12) shift = 9; // psx-spx: 13 to 15 are not valid and act like 9
    const std::uint32_t filter = std::min(header >> 4 & 7u, 4u);
    for (std::uint32_t i = 0; i < samples_per_block; ++i) {
        const std::uint16_t four = memory_[(voice.current + 1 + i / 4) & address_mask];
        const std::uint32_t nibble = four >> (i % 4 * 4) & 0xFu;
        std::int32_t value = static_cast<std::int16_t>(nibble << 12) >> shift;
        value += (voice.previous1 * prediction1[filter] + voice.previous2 * prediction2[filter] + 32) >> 6;
        value = clamp16(value);
        voice.previous2 = voice.previous1;
        voice.previous1 = value;
        voice.samples[3 + i] = static_cast<std::int16_t>(value);
    }
}

void Spu2::finish_block(Core& core, unsigned number) const {
    Voice& voice = core.voices[number];
    const std::uint8_t flags = block_flags(voice.current);
    if (flags & flag_end) {
        core.ended |= 1u << number;
        voice.current = voice.loop;
        if ((flags & flag_repeat) == 0) {
            voice.active = false;
            voice.phase = Phase::off;
            voice.envelope = 0;
            voice.position = 0;
        }
    } else {
        voice.current = (voice.current + halfwords_per_block) & address_mask;
    }
    if (block_flags(voice.current) & flag_loop_start) voice.loop = voice.current;
}

void Spu2::move_envelope(Voice& voice) {
    const auto enter = [&voice](Phase phase) {
        voice.phase = phase;
        voice.envelope_counter = 0;
    };
    const auto move = [&voice](const Ramp& ramp) { move_level(voice.envelope, voice.envelope_counter, ramp); };
    switch (voice.phase) {
    case Phase::attack: {
        const std::uint32_t rate = voice.adsr1 >> 8 & 0x7Fu;
        move({rate, (voice.adsr1 & 0x8000) != 0, false, false, rate == 0x7F});
        if (voice.envelope >= 0x7FFF) enter(Phase::decay);
        break;
    }
    case Phase::decay: {
        const std::uint32_t rate = (voice.adsr1 >> 4 & 0xFu) << 2;
        move({rate, true, true, false, false});
        const std::int32_t sustain_level = std::min(((voice.adsr1 & 0xF) + 1) * 0x800, 0x7FFF);
        if (voice.envelope <= sustain_level) enter(Phase::sustain);
        break;
    }
    case Phase::sustain: {
        const std::uint32_t rate = voice.adsr2 >> 6 & 0x7Fu;
        move({rate, (voice.adsr2 & 0x8000) != 0, (voice.adsr2 & 0x4000) != 0, false, rate == 0x7F});
        break;
    }
    case Phase::release: {
        const std::uint32_t shift = voice.adsr2 & 0x1F;
        move({shift << 2, (voice.adsr2 & 0x20) != 0, true, false, shift == 0x1F});
        if (voice.envelope <= 0) {
            voice.envelope = 0;
            voice.phase = Phase::off;
            voice.active = false;
        }
        break;
    }
    case Phase::off: break;
    }
}

void Spu2::run_noise(unsigned number) {
    Core& core = cores_[number];
    const std::uint16_t attribute = core_register(number, attributes);
    const std::int32_t reload = 0x20000 >> (attribute >> 10 & 0xF);
    core.noise_timer -= 4 + (attribute >> 8 & 3);
    if (core.noise_timer >= 0) return;
    const std::uint32_t level = core.noise_level;
    const std::uint32_t parity = (level >> 15 ^ level >> 12 ^ level >> 11 ^ level >> 10 ^ 1) & 1;
    core.noise_level = static_cast<std::uint16_t>(level * 2 + parity);
    core.noise_timer += reload;
    if (core.noise_timer < 0) core.noise_timer += reload; // the highest frequency needs it twice
}

// ---- Reverb. It works at half the rate: left and right take turns, sample by sample. ----

Spu2::Stereo Spu2::run_reverb(unsigned number, Stereo input) {
    Reverb& reverb = cores_[number].reverb;
    const std::uint32_t newest = reverb.newest;
    reverb.input[0][newest] = static_cast<std::int16_t>(input.left);
    reverb.input[1][newest] = static_cast<std::int16_t>(input.right);

    const std::uint32_t start = address_register(number, effect_start);
    const std::uint32_t end = (core_register(number, effect_end) & 0xFu) << 16 | 0xFFFF;
    const unsigned side = reverb.right ? 1 : 0;
    const std::int32_t result = end >= start ? reverb_sample(number, side, start, end - start + 1) : 0;
    reverb.output[side][newest] = static_cast<std::int16_t>(result);
    reverb.output[side ^ 1][newest] = 0; // the filter fills this gap in the other side

    Stereo sum;
    for (std::uint32_t i = 0; i < 39; ++i) {
        const std::uint32_t at = (newest + 64 - 38 + i) % 64;
        sum.left += resampling[i] * reverb.output[0][at];
        sum.right += resampling[i] * reverb.output[1][at];
    }
    reverb.newest = (newest + 1) % 64;
    if (reverb.right) ++reverb.position;
    reverb.right = !reverb.right;
    return {clamp16(sum.left >> 14), clamp16(sum.right >> 14)};
}

// The formula of psx-spx, "SPU Reverb Formula", for one side.
std::int32_t Spu2::reverb_sample(unsigned number, unsigned side, std::uint32_t start, std::uint32_t size) {
    Reverb& reverb = cores_[number].reverb;
    if (reverb.position >= size) reverb.position = 0;

    // All addresses are relative to a point that walks through the effect area, and wrap around in it.
    const auto offset = [&](std::uint32_t which) { return address_register(number, reverb_addresses + which * 4); };
    const auto place = [&](std::uint32_t which, std::uint32_t back = 0) {
        return start + (reverb.position + offset(which) + size - back) % size;
    };
    const auto stored = [&](std::uint32_t at) -> std::int32_t { return static_cast<std::int16_t>(memory_[at]); };
    const auto volume = [&](std::uint32_t which) { return mix_volume(number, reverb_volumes + which * 2); };

    std::int32_t filtered = 0;
    for (std::uint32_t i = 0; i < 39; ++i)
        filtered += resampling[i] * reverb.input[side][(reverb.newest + 64 - 38 + i) % 64];
    const std::int32_t input = scale(clamp16(filtered >> 15), volume(vLIN + side));

    // In every pair of address registers the right side follows the left one.
    // Reflections: one from the same side, one from the other side.
    const auto reflect = [&](std::uint32_t from, std::uint32_t to) {
        const std::int32_t before = stored(place(to, 1));
        return scale(input + scale(stored(place(from)), volume(vWALL)) - before, volume(vIIR)) + before;
    };
    const std::int32_t same = reflect(dLSAME + side, mLSAME + side);
    const std::int32_t other = reflect(side ? dLDIFF : dRDIFF, mLDIFF + side);

    // Early echoes, then two all-pass filters.
    std::int32_t result = scale(stored(place(mLCOMB1 + side)), volume(vCOMB1)) +
                          scale(stored(place(mLCOMB2 + side)), volume(vCOMB2)) +
                          scale(stored(place(mLCOMB3 + side)), volume(vCOMB3)) +
                          scale(stored(place(mLCOMB4 + side)), volume(vCOMB4));
    const std::int32_t delayed1 = stored(place(mLAPF1 + side, offset(dAPF1) % size));
    const std::int32_t pass1 = result - scale(delayed1, volume(vAPF1));
    result = delayed1 + scale(pass1, volume(vAPF1));
    const std::int32_t delayed2 = stored(place(mLAPF2 + side, offset(dAPF2) % size));
    const std::int32_t pass2 = result - scale(delayed2, volume(vAPF2));
    result = delayed2 + scale(pass2, volume(vAPF2));

    // Without this bit the reverb still reads and is heard; it only stops writing.
    if (core_register(number, attributes) & attribute_reverb_writes) {
        memory_[place(mLSAME + side)] = as_register(clamp16(same));
        memory_[place(mLDIFF + side)] = as_register(clamp16(other));
        memory_[place(mLAPF1 + side)] = as_register(clamp16(pass1));
        memory_[place(mLAPF2 + side)] = as_register(clamp16(pass2));
    }
    return clamp16(result);
}

} // namespace sound
