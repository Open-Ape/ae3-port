#include "libsd.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>

namespace sound {
namespace {

// Registers by the names that ps2sdk and ps2tek give them. They repeat for core 1 at +0x400, the volumes from
// 0x760 on at +0x28.
enum Register : std::uint32_t {
    pmon = 0x180, non = 0x184, vmixl = 0x188, vmixel = 0x18C, vmixr = 0x190, vmixer = 0x194, mmix = 0x198, attr = 0x19A,
    kon = 0x1A0, koff = 0x1A4, tsa_high = 0x1A8, tsa_low = 0x1AA, transfer_data = 0x1AC, admas = 0x1B0,
    voice_address = 0x1C0, effect_start_high = 0x2E0, effect_start_low = 0x2E2, effect_offsets = 0x2E4,
    effect_end = 0x33C, endx = 0x340, status = 0x344,
    master = 0x760, effect_out = 0x764, core_in = 0x768, input_volume = 0x76C, effect_volumes = 0x774,
    digital_out = 0x7C0, digital_mode = 0x7C6, digital_media = 0x7C8, digital_unknown = 0x7CA,
};
constexpr std::uint32_t next_core = 0x400;
constexpr std::uint32_t next_core_volume = 0x28;

constexpr std::uint16_t attr_transfer = 0x30; // which way sound data goes: 0 none, 0x10 by hand, 0x20 in, 0x30 out
constexpr std::uint16_t attr_effect = 0x80;
constexpr std::uint16_t status_done = 0x80;
constexpr std::uint16_t status_busy = 0x400;
constexpr std::uint32_t block = transfer_block;

// Bits 8 to 15 of an entry.
constexpr std::uint16_t registers[] = {
    0x000, 0x002, 0x004, 0x006, 0x008, 0x00A, 0x00C, 0x00E, 0x198, 0x760, 0x762, 0x764, 0x766, 0x768,
    0x76A, 0x76C, 0x76E, 0x770, 0x772, 0x180, 0x184, 0x1A0, 0x1A4, 0x340, 0x188, 0x18C, 0x190, 0x194,
    0x2E0, 0x33C, 0x1A8, 0x19C, 0x1C0, 0x1C4, 0x1C8, 0x19A, 0x1A8, 0x1AC, 0x1AE, 0x1B0, 0x344,
};
constexpr std::uint32_t effect_end_entry = 0x1D00;

std::uint32_t register_of(std::uint32_t entry) {
    const std::uint32_t number = entry >> 8 & 0xFF;
    if (number >= std::size(registers)) {
        std::ostringstream text;
        text << "libsd: entry 0x" << std::hex << entry << " is no register of the sound chip";
        throw std::runtime_error(text.str());
    }
    return registers[number];
}

std::uint32_t place_of(std::uint32_t entry) {
    const std::uint32_t core = entry & 1 ? (entry & 0x80 ? next_core_volume : next_core) : 0;
    return register_of(entry) + core + ((entry & 0x3E) << 3);
}

// Size of the effect's memory in bytes, and what goes into its registers, for the modes 0 to 9. These are the well-known
// presets of the PlayStation (psx-spx, "SPU Reverb Examples": off, room, studio small, medium and large, hall, space
// echo, echo, delay, pipe); addresses count 4 halfwords.
constexpr std::uint32_t effect_sizes[10] = {0x10,   0x26C0, 0x1F40,  0x4840,  0x6FE0,
                                            0xADE0, 0xF6C0, 0x18040, 0x18040, 0x3C00};
using Preset = std::array<std::uint16_t, 32>;
constexpr Preset presets[10] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0x007D, 0x005B, 0x6D80, 0x54B8, 0xBED0, 0x0000, 0x0000, 0xBA80, 0x5800, 0x5300, 0x04D6,
     0x0333, 0x03F0, 0x0227, 0x0374, 0x01EF, 0x0336, 0x01B7, 0x0335, 0x01B6, 0x0334, 0x01B5,
     0x0334, 0x01B5, 0x0334, 0x01B5, 0x01B4, 0x0136, 0x00B8, 0x005C, 0x8000, 0x8000},
    {0x0033, 0x0025, 0x70F0, 0x4FA8, 0xBCE0, 0x4410, 0xC0F0, 0x9C00, 0x5280, 0x4EC0, 0x03E4,
     0x031B, 0x03A4, 0x02AF, 0x0372, 0x0266, 0x031C, 0x025D, 0x025C, 0x018E, 0x022F, 0x0135,
     0x01D2, 0x00B7, 0x018F, 0x00B5, 0x00B4, 0x0080, 0x004C, 0x0026, 0x8000, 0x8000},
    {0x00B1, 0x007F, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xB4C0, 0x5280, 0x4EC0, 0x0904,
     0x076B, 0x0824, 0x065F, 0x07A2, 0x0616, 0x076C, 0x05ED, 0x05EC, 0x042E, 0x050F, 0x0305,
     0x0462, 0x02B7, 0x042F, 0x0265, 0x0264, 0x01B2, 0x0100, 0x0080, 0x8000, 0x8000},
    {0x00E3, 0x00A9, 0x6F60, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xA680, 0x5680, 0x52C0, 0x0DFB,
     0x0B58, 0x0D09, 0x0A3C, 0x0BD9, 0x0973, 0x0B59, 0x08DA, 0x08D9, 0x05E9, 0x07EC, 0x04B0,
     0x06EF, 0x03D2, 0x05EA, 0x031D, 0x031C, 0x0238, 0x0154, 0x00AA, 0x8000, 0x8000},
    {0x01A5, 0x0139, 0x6000, 0x5000, 0x4C00, 0xB800, 0xBC00, 0xC000, 0x6000, 0x5C00, 0x15BA,
     0x11BB, 0x14C2, 0x10BD, 0x11BC, 0x0DC1, 0x11C0, 0x0DC3, 0x0DC0, 0x09C1, 0x0BC4, 0x07C1,
     0x0A00, 0x06CD, 0x09C2, 0x05C1, 0x05C0, 0x041A, 0x0274, 0x013A, 0x8000, 0x8000},
    {0x033D, 0x0231, 0x7E00, 0x5000, 0xB400, 0xB000, 0x4C00, 0xB000, 0x6000, 0x5400, 0x1ED6,
     0x1A31, 0x1D14, 0x183B, 0x1BC2, 0x16B2, 0x1A32, 0x15EF, 0x15EE, 0x1055, 0x1334, 0x0F2D,
     0x11F6, 0x0C5D, 0x1056, 0x0AE1, 0x0AE0, 0x07A2, 0x0464, 0x0232, 0x8000, 0x8000},
    {0x0003, 0x0003, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x8100, 0x0000, 0x0000, 0x1FFD,
     0x0FFD, 0x1009, 0x0009, 0x0000, 0x0000, 0x1009, 0x0009, 0x1FFF, 0x1FFF, 0x1FFE, 0x1FFE,
     0x1FFE, 0x1FFE, 0x1FFE, 0x1FFE, 0x1008, 0x1004, 0x0008, 0x0004, 0x8000, 0x8000},
    {0x0003, 0x0003, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1FFD,
     0x0FFD, 0x1009, 0x0009, 0x0000, 0x0000, 0x1009, 0x0009, 0x1FFF, 0x1FFF, 0x1FFE, 0x1FFE,
     0x1FFE, 0x1FFE, 0x1FFE, 0x1FFE, 0x1008, 0x1004, 0x0008, 0x0004, 0x8000, 0x8000},
    {0x0017, 0x0013, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0x8500, 0x5F80, 0x54C0, 0x0371,
     0x02AF, 0x02E5, 0x01DF, 0x02B0, 0x01D7, 0x0358, 0x026A, 0x01D6, 0x011E, 0x012D, 0x00B1,
     0x011F, 0x0059, 0x01A0, 0x00E3, 0x0058, 0x0040, 0x0028, 0x0014, 0x8000, 0x8000},
};

} // namespace

void Libsd::set_register(std::uint32_t entry, std::uint16_t value) { machine_.write(place_of(entry), value); }

std::uint16_t Libsd::get_register(std::uint32_t entry) { return machine_.read(place_of(entry)); }

void Libsd::set_voices(std::uint32_t entry, std::uint32_t voices) {
    const std::uint32_t place = register_of(entry) + (entry & 1) * next_core;
    machine_.write(place, static_cast<std::uint16_t>(voices));
    machine_.write(place + 2, static_cast<std::uint16_t>(voices >> 16 & 0xFF));
}

void Libsd::set_address(std::uint32_t entry, std::uint32_t bytes) {
    const std::uint32_t place = register_of(entry) + (entry & 1) * next_core + (entry & 0x3E) * 6;
    machine_.write(place, static_cast<std::uint16_t>(bytes >> 17));
    // The end of the effect's memory has no low half: it is always the last byte of 128 KB.
    if ((entry & 0xFF00) != effect_end_entry) machine_.write(place + 2, static_cast<std::uint16_t>(bytes >> 1 & 0xFFF8));
}

std::uint32_t Libsd::get_address(std::uint32_t entry) {
    const std::uint32_t place = register_of(entry) + (entry & 1) * next_core + (entry & 0x3E) * 6;
    const auto high = [&] { return std::uint32_t{machine_.read(place)} << 17; };
    const auto low = [&] { return std::uint32_t{machine_.read(place + 2)} << 1; };
    const std::uint32_t first_high = high();
    if ((entry & 0xFF00) == effect_end_entry) return first_high | 0x1FFFF;
    const std::uint32_t first_low = low();
    // LSAX and NAX move while the voice plays, so the two halves may not fit together. The library looks again, and
    // believes the second look if the high half has changed. Otherwise the first one was as good.
    if (const std::uint32_t number = entry & 0xFF00; number == 0x2100 || number == 0x2200) {
        const std::uint32_t second_high = high(), second_low = low();
        if (second_high != first_high) return second_high | second_low;
    }
    return first_high | first_low;
}

void Libsd::change_attribute(unsigned core, std::uint16_t clear, std::uint16_t set) {
    const std::uint32_t place = attr + core * next_core;
    machine_.write(place, static_cast<std::uint16_t>((machine_.read(place) & ~clear) | set));
}

void Libsd::set_core_attribute(std::uint32_t entry, std::uint16_t value) {
    const std::uint32_t kind = entry & 0xFFFE;
    if (kind == 10) return set_digital_output(value);
    const std::uint32_t core = entry & 1;
    if (kind == 8) return change_attribute(core, 0x3F00, static_cast<std::uint16_t>((value & 0x3F) << 8)); // noise clock
    // 2 is the effect, 4 the chip's interrupt, 6 the mute bit. The rest is what the library's table gives.
    constexpr unsigned bits[8] = {0, 7, 6, 14, 8, 0, 0, 0};
    const unsigned bit = bits[(entry & 0xE) / 2];
    change_attribute(core, static_cast<std::uint16_t>(1u << bit), static_cast<std::uint16_t>((value & 1u) << bit));
}

void Libsd::set_digital_output(std::uint16_t value) {
    std::uint32_t out = machine_.read(digital_out) & 0xFE57u;
    std::uint32_t mode = machine_.read(digital_mode) & 0xFFF9u;
    switch (value & 0xF) {
    case 0: out |= 0x20; break;
    case 1: out |= 0x100; mode |= 2; break;
    case 2: break;
    case 3: out |= 0x100; break;
    default: return;
    }
    mode = value & 0x80 ? mode | 0x8000 : mode & 0x7FFF;
    const std::uint32_t media = value & 0xF00;
    machine_.write(digital_media, media == 0x400 ? 0 : 0x200);
    mode = (mode & 0xC0FF) | (media == 0x800 ? 0x1900 : media == 0x400 ? 0x100 : 0x900);
    machine_.write(digital_out, static_cast<std::uint16_t>(out));
    machine_.write(digital_mode, static_cast<std::uint16_t>(mode));
}

// The library also programs the bus timing and the DMA priorities of the IOP here; the chip does not see that.
void Libsd::init(std::uint32_t warm) {
    const bool is_warm = (warm & 0xF) != 0;
    machine_.write(digital_mode, 0x900);
    machine_.write(digital_media, 0x200);
    machine_.write(digital_unknown, 8);
    if (!is_warm) reset_chip();
    for (Channel& channel : channels_) channel = {};
    if (!is_warm) {
        effect_mode_ = {};
        for (unsigned core = 0; core < core_count; ++core) {
            machine_.write(effect_start_high + core * next_core, static_cast<std::uint16_t>(0xE + core));
            machine_.write(effect_start_low + core * next_core, 0xFFF8);
        }
    }
    for (unsigned channel = 0; channel < core_count; ++channel) notify(channel);
    set_up_voices();
    set_up_mixer(is_warm);
    started_ = true;
}

void Libsd::reset_chip() {
    const auto silence = [&] {
        for (const std::uint32_t core : {0u, next_core_volume})
            for (const std::uint32_t side : {0u, 2u}) machine_.write(master + core + side, 0);
    };
    machine_.write(digital_out, 0);
    machine_.write(digital_out, 0x8000);
    silence();
    machine_.write(admas, 0);
    machine_.write(admas + next_core, 0);
    machine_.write(attr, 0);
    machine_.write(attr + next_core, 0);
    machine_.write(attr, 0x8000);
    machine_.write(attr + next_core, 0x8000);
    silence();
    // Until both cores have nothing to do. The library gives up after as many tries.
    for (int tries = 0; tries < 3841; ++tries)
        if ((machine_.read(status) & 0x7FF) == 0 && (machine_.read(status + next_core) & 0x7FF) == 0) break;
    for (const std::uint32_t core : {0u, next_core}) {
        machine_.write(koff + core, 0xFFFF);
        machine_.write(koff + core + 2, 0xFF);
    }
    for (const std::uint32_t what : {pmon, non})
        for (const std::uint32_t core : {0u, next_core})
            for (const std::uint32_t half : {0u, 2u}) machine_.write(what + core + half, 0);
}

// Writes one silent block to sound memory at 0x5000 and lets every voice stand there, so that no voice plays what is
// in memory by chance. The library writes core 1, reads it back, and gives core 0 what it read.
void Libsd::set_up_voices() {
    constexpr std::uint16_t silent_block = 0x2800;
    constexpr std::uint16_t flags_go_on_at_loop = 0x0700;
    const auto both = [&](std::uint32_t place, std::uint16_t value) {
        machine_.write(place + next_core, value);
        machine_.write(place, machine_.read(place + next_core));
    };
    change_attribute(0, attr_transfer, 0);
    machine_.write(tsa_high, 0);
    machine_.write(tsa_low, silent_block);
    machine_.write(transfer_data, flags_go_on_at_loop);
    for (int i = 1; i < 8; ++i) machine_.write(transfer_data, 0);
    change_attribute(0, attr_transfer, 0x10);
    while (machine_.read(status) & status_busy) {}
    change_attribute(0, attr_transfer, 0);
    for (std::uint32_t voice = 0; voice < 24; ++voice) {
        both(voice * 0x10, 0);
        both(voice * 0x10 + 2, 0);
        both(voice * 0x10 + 4, 0x3FFF); // as fast as it goes, so that the silent block is over soon
        both(voice * 0x10 + 6, 0);
        both(voice * 0x10 + 8, 0);
        both(voice_address + voice * 12, 0);
        both(voice_address + voice * 12 + 2, silent_block);
    }
    both(kon, 0xFFFF);
    both(kon + 2, 0xFF);
    both(koff, 0xFFFF);
    both(koff + 2, 0xFF);
    machine_.write(endx + 2, 0);
    machine_.write(endx, machine_.read(endx + 2));
    machine_.write(endx + next_core + 2, 0);
    machine_.write(endx + next_core, machine_.read(endx + next_core + 2));
}

void Libsd::set_up_mixer(bool warm) {
    machine_.write(digital_out, 0xC032);
    machine_.write(attr, warm ? 0xC080 : 0xC000);
    machine_.write(attr + next_core, warm ? 0xC081 : 0xC001);
    for (const std::uint32_t core : {0u, next_core})
        for (const std::uint32_t what : {vmixl, vmixr, vmixel, vmixer}) {
            machine_.write(core + what, 0xFFFF);
            machine_.write(core + what + 2, 0xFF);
        }
    machine_.write(mmix, 0xFF0);
    machine_.write(mmix + next_core, 0xFFC);
    if (!warm) {
        for (const std::uint32_t what : {master, effect_out})
            for (const std::uint32_t core : {0u, next_core_volume})
                for (const std::uint32_t side : {0u, 2u}) machine_.write(what + core + side, 0);
        machine_.write(effect_end, 0xE);
        machine_.write(effect_end + next_core, 0xF);
    }
    // Core 0 plays into core 1 at full volume.
    for (const std::uint32_t side : {0u, 2u}) machine_.write(core_in + side, 0);
    for (const std::uint32_t side : {0u, 2u}) machine_.write(core_in + next_core_volume + side, 0x7FFF);
    for (const std::uint32_t core : {0u, next_core_volume})
        for (const std::uint32_t side : {0u, 2u}) machine_.write(input_volume + core + side, 0);
}

// The library also asks the DMA channel whether it runs. While it does, one of these two registers says so as well.
bool Libsd::channel_free(unsigned channel) {
    if (machine_.read(attr + channel * next_core) & attr_transfer) return false;
    return machine_.read(admas + channel * next_core) == 0;
}

int Libsd::begin_voice_transfer(unsigned channel, std::uint32_t size, std::uint32_t address) {
    if (size == 0) return wrong_argument;
    if (!channel_free(channel)) return channel_busy;
    if (!channels_[channel].idle) return busy;
    const std::uint32_t place = address >> 1 & ~7u;
    machine_.write(tsa_low + channel * next_core, static_cast<std::uint16_t>(place));
    machine_.write(tsa_high + channel * next_core, static_cast<std::uint16_t>(place >> 16));
    (void)machine_.read(tsa_high + channel * next_core);
    channels_[channel].signal = false;
    channels_[channel].idle = false;
    return 0;
}

int Libsd::send_to_voices(unsigned channel, std::span<const std::uint8_t> memory, std::uint32_t address) {
    if (const int error = begin_voice_transfer(channel, static_cast<std::uint32_t>(memory.size()), address)) return error;
    channels_[channel].use = Use::send;
    change_attribute(channel, attr_transfer, 0x20);
    machine_.send(channel, memory);
    return static_cast<int>(memory.size());
}

int Libsd::receive_from_voices(unsigned channel, std::span<std::uint8_t> memory, std::uint32_t address) {
    if (const int error = begin_voice_transfer(channel, static_cast<std::uint32_t>(memory.size()), address)) return error;
    channels_[channel].use = Use::receive;
    change_attribute(channel, 0, 0x30);
    machine_.receive(channel, memory);
    return static_cast<int>(memory.size());
}

bool Libsd::Done::await_ready() {
    const Channel& channel = library_.channels_[channel_];
    nothing_to_wait_for_ = channel.idle;
    if (!nothing_to_wait_for_) library_.machine_.interruption_point();
    // Before init there is no event flag to wait for, and the wait fails at once.
    return channel.idle || channel.signal || !library_.started_;
}

void Libsd::Done::await_suspend(std::coroutine_handle<> thread) {
    waiter_ = {thread, static_cast<int>(channel_), false};
    library_.waiters_.push_back(&waiter_);
}

void Libsd::Done::await_resume() {
    Channel& channel = library_.channels_[channel_];
    if (nothing_to_wait_for_) return;
    library_.machine_.interruption_point();
    channel.finished = false;
    channel.idle = true;
}

void Libsd::notify(unsigned channel) {
    channels_[channel].signal = true;
    for (Waiter* waiter : waiters_)
        if (waiter->core == static_cast<int>(channel)) {
            waiter->ready = true;
            waiter->core = -1;
        }
    std::erase_if(waiters_, [](const Waiter* waiter) { return waiter->core < 0; });
}

void Libsd::set_transfer_handler(unsigned channel, Handler handler) {
    machine_.interruption_point();
    channels_.at(channel).handler = std::move(handler);
}

int Libsd::send_to_input(unsigned channel, std::span<const std::uint8_t> memory, bool loop) {
    const bool is_free = channel_free(channel);
    if (memory.empty()) return wrong_argument;
    if (!is_free) return channel_busy;
    Channel& state = channels_[channel];
    state.use = loop ? Use::input_loop : Use::input;
    state.memory = memory;
    state.half = 0;
    change_attribute(channel, attr_transfer, 0);
    machine_.write(tsa_high + channel * next_core, 0);
    machine_.write(tsa_low + channel * next_core, 0);
    machine_.write(admas + channel * next_core, static_cast<std::uint16_t>(1u << channel));
    const std::size_t size = loop ? memory.size() / 2 : memory.size();
    machine_.send(channel, memory.first(size));
    return static_cast<int>(size);
}

void Libsd::set_transfer_bits_off(unsigned core) {
    const std::uint32_t place = attr + core * next_core;
    change_attribute(core, attr_transfer, 0);
    while (machine_.read(place) & attr_transfer) {}
}

void Libsd::stop_input(unsigned channel) {
    (void)channel_free(channel); // the library looks before it knows that it is to stop
    Channel& state = channels_[channel];
    machine_.interruption_point();
    state.use = Use::nothing;
    const std::uint32_t core = channel * next_core;
    if (machine_.read(attr + core) & attr_transfer) set_transfer_bits_off(channel);
    if (machine_.read(admas + core) & 7) machine_.write(admas + core, 0);
    notify(channel);
    state.finished = false;
    state.idle = true;
}

std::uint32_t Libsd::block_transfer_status(unsigned channel) {
    (void)machine_.read(admas + channel * next_core); // decides over the address part, which nobody uses
    return channels_[channel].half ? second_half : 0;
}

void Libsd::end_input(unsigned channel) {
    const std::uint32_t core = channel * next_core;
    change_attribute(channel, attr_transfer, 0);
    machine_.write(admas + core, 0);
    (void)machine_.read(admas + core);
}

void Libsd::transfer_done(unsigned channel) {
    if (!started_) return; // nobody has asked for the interrupt yet
    Channel& state = channels_.at(channel);
    switch (state.use) {
    case Use::nothing: return;
    case Use::send: case Use::receive:
        while (!(machine_.read(status + channel * next_core) & status_done)) {}
        set_transfer_bits_off(channel);
        notify(channel);
        if (state.handler) {
            state.idle = true;
            state.handler(channel);
        } else {
            state.finished = true;
        }
        return;
    case Use::input_loop: {
        state.half ^= 1;
        const std::size_t half = state.memory.size() / 2;
        machine_.send(channel, state.memory.subspan(state.half * half, half));
        break;
    }
    case Use::input: end_input(channel); break;
    }
    if (state.handler) state.handler(channel);
}

// Where the effect's memory begins if it ends at the core's effect end.
std::uint32_t Libsd::find_effect_start(unsigned core, std::uint32_t mode) {
    const std::uint32_t end = std::uint32_t{machine_.read(effect_end + core * next_core)} << 17 | 0x1FFFF;
    return end - (effect_sizes[mode] - 1);
}

void Libsd::write_effect(unsigned core, const std::array<std::uint16_t, 32>& values) {
    const std::uint32_t volumes = effect_volumes + core * next_core_volume;
    std::uint32_t offset = effect_offsets + core * next_core;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i >= 2 && i < 10) {
            machine_.write(volumes + static_cast<std::uint32_t>(i - 2) * 2, values[i]);
        } else if (i >= 30) {
            machine_.write(volumes + 0x10 + static_cast<std::uint32_t>(i - 30) * 2, values[i]);
        } else {
            const std::uint32_t halfwords = std::uint32_t{values[i]} * 4;
            machine_.write(offset, static_cast<std::uint16_t>(halfwords >> 16));
            machine_.write(offset + 2, static_cast<std::uint16_t>(halfwords));
            offset += 4;
        }
    }
}

Task<int> Libsd::clear_effect_memory(unsigned core, unsigned channel, std::uint32_t mode, Waiter& waiter) {
    static constexpr std::array<std::uint8_t, 1024> zeros{};
    mode &= 0xFF;
    if (mode >= std::size(effect_sizes)) co_return wrong_argument;
    if (mode == 0) co_return 0;
    if (!channel_free(channel)) co_return channel_busy;
    if (!channels_[channel].idle) co_return busy;

    // The first piece makes up for a size that is no multiple of 64, so that the last one ends exactly at the end.
    // Addresses are in halfwords from here on, because the library halves them, and doubles them again for the transfer.
    std::uint32_t size = effect_sizes[mode];
    std::uint32_t address = find_effect_start(core, mode) >> 1;
    std::uint32_t next = 0;
    if (size % block != 0) {
        size = size / block * block;
        const std::uint32_t end = std::uint32_t{machine_.read(effect_end + core * next_core)} << 17 | 0x1FFFF;
        next = (end - (size - 1)) >> 1;
    }
    const Handler handler = std::exchange(channels_[channel].handler, nullptr);
    int result = 0;
    const auto piece = [&](std::uint32_t bytes) { return send_to_voices(channel, std::span(zeros).first(bytes), address * 2); };
    if (next != 0) {
        result = piece(block);
        if (result >= 0) {
            co_await transfer_end(channel, waiter);
            address = next;
        }
    }
    while (result >= 0 && size != 0) {
        const std::uint32_t bytes = std::min(size, static_cast<std::uint32_t>(zeros.size()));
        result = piece(bytes);
        if (result < 0) break;
        co_await transfer_end(channel, waiter);
        size -= bytes;
        address += 512;
    }
    channels_[channel].handler = handler;
    co_return std::min(result, 0);
}

Task<int> Libsd::set_effect(unsigned core, const EffectAttributes& attributes, Waiter& waiter) {
    machine_.interruption_point();
    const bool clear = attributes.mode & EffectAttributes::clear_memory;
    const unsigned channel = clear && (attributes.mode & EffectAttributes::clear_over_channel_1) ? 1 : 0;
    const std::uint32_t mode = attributes.mode & 0xFF;
    if (mode >= std::size(presets)) co_return wrong_argument;
    const std::uint32_t mode_before = std::exchange(effect_mode_.at(core), mode);

    effect_start_[core] = find_effect_start(core, mode);
    Preset values = presets[mode];
    if (mode == 7 || mode == 8) { // echo and delay: the caller chooses the time and how much comes back
        machine_.interruption_point();
        const std::uint32_t half = (attributes.delay + 1) * 32;
        const auto set = [&](std::size_t which, std::uint32_t value) { values[which] = static_cast<std::uint16_t>(value); };
        set(10, half * 2 - values[0]);
        set(11, half - values[1]);
        set(16, values[17] + half);
        set(12, values[13] + half);
        set(27, values[29] + half);
        set(26, values[28] + half);
        set(7, attributes.feedback * 0x102);
    }

    // The effect must not write into its memory while that changes.
    int result = 0;
    const bool was_on = machine_.read(attr + core * next_core) & attr_effect;
    if (was_on) change_attribute(core, attr_effect, 0);
    if (was_on && clear) result = co_await clear_effect_memory(core, channel, mode_before, waiter);
    if (result >= 0) {
        machine_.write(effect_out + core * next_core_volume, attributes.depth_left);
        machine_.write(effect_out + core * next_core_volume + 2, attributes.depth_right);
        write_effect(core, values);
        machine_.write(effect_start_high + core * next_core, static_cast<std::uint16_t>(effect_start_[core] >> 17));
        machine_.write(effect_start_low + core * next_core, static_cast<std::uint16_t>(effect_start_[core] >> 1));
        (void)machine_.read(effect_start_low + core * next_core);
        if (clear) result = co_await clear_effect_memory(core, channel, mode, waiter);
    }
    if (was_on) {
        change_attribute(core, 0, attr_effect);
        (void)machine_.read(attr + core * next_core);
    }
    co_return result;
}

} // namespace sound
