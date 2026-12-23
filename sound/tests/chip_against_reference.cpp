// Drives sound::Spu2 and the chip of ps2xIOP with the same random accesses at the same times and compares every value
// read, every sample, and at the end of each run the whole sound memory. The reference has no sound input and no
// interrupt, so ADMAS stays off and ATTR bit 6 clear.
//
// Arguments: number of seeds (400), accesses per seed (6000), first seed (1). A seed gives another sequence with
// another compiler, because the order in which the random numbers of one expression are drawn is up to it.

#include "../sound/spu2.h"
#include "emulator/devices/iop_spu2.h"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {

using Reference = ps2x::iop::detail::IopSpu2;

struct Counts {
    std::uint64_t reads = 0, writes = 0, transfers = 0, samples = 0, loud_samples = 0, differences = 0;
    std::uint64_t memory_words = 0; // sound memory that is not zero at the end, to show that the reverb wrote
};

class Pair {
public:
    Pair(std::uint32_t seed, Counts& counts) : random_(seed), seed_(seed), counts_(counts) {
        reference_.attachClock(&cycle_);
        reference_.reset();
    }

    void run(unsigned accesses) {
        // Half of the seeds stay near values a driver would write; the others write anything.
        wild_ = seed_ % 2 == 0;
        fill_memory();
        set_up_cores();
        for (unsigned i = 0; i < accesses && counts_.differences == 0; ++i) {
            pass_time();
            access();
            if (i % 64 == 63) compare_output();
        }
        cycle_ += 50 * 768;
        compare_output();
        for (std::uint32_t offset = 0; offset < 0x800; offset += 2) read(offset);
        for (std::uint32_t at = 0; at < 0x100000; ++at) {
            const std::uint16_t expected = reference_.ramHalfword(at), got = chip_.memory(at);
            counts_.memory_words += got != 0;
            if (expected != got) differ("sound memory", at, expected, got);
        }
    }

private:
    std::uint32_t below(std::uint32_t limit) { return static_cast<std::uint32_t>(random_()) % limit; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }
    std::uint16_t any() { return static_cast<std::uint16_t>(random_()); }

    void differ(const char* what, std::uint32_t where, unsigned expected, unsigned got) {
        if (counts_.differences++ < 20)
            std::printf("seed %u cycle %llu: %s 0x%X is 0x%X, reference 0x%X\n", seed_,
                        static_cast<unsigned long long>(cycle_), what, where, got, expected);
    }

    void pass_time() {
        const std::uint32_t kind = below(100);
        if (kind < 40) return;
        if (kind < 70) cycle_ += below(400);
        else if (kind < 90) cycle_ += below(4000);
        else if (kind < 99) cycle_ += below(30000);
        else cycle_ += below(400000);
    }

    void write(std::uint32_t offset, std::uint16_t value) {
        if (offset % 0x400 == 0x19A && offset < 0x760) value &= 0xFFBF;
        if (offset % 0x400 == 0x1B0) value &= 0xFFFC;
        ++counts_.writes;
        reference_.write16(Reference::kBase + offset, value);
        chip_.run_to(cycle_);
        chip_.write(offset, value);
    }

    void write_address(std::uint32_t offset, std::uint32_t address) {
        write(offset, static_cast<std::uint16_t>(address >> 16));
        write(offset + 2, static_cast<std::uint16_t>(address));
    }

    void read(std::uint32_t offset) {
        ++counts_.reads;
        const std::uint16_t expected = reference_.read16(Reference::kBase + offset);
        chip_.run_to(cycle_);
        const std::uint16_t got = chip_.read(offset);
        if (expected != got) differ("register", offset, expected, got);
    }

    void compare_output() {
        reference_.flush();
        chip_.run_to(cycle_);
        const std::vector<std::int16_t>& expected = reference_.pendingOutput();
        const std::vector<std::int16_t> got = chip_.take_output();
        if (expected.size() != got.size())
            differ("number of samples", 0, static_cast<unsigned>(expected.size()), static_cast<unsigned>(got.size()));
        for (std::size_t i = 0; i < std::min(expected.size(), got.size()); ++i) {
            counts_.loud_samples += got[i] != 0;
            if (expected[i] != got[i])
                differ("sample", static_cast<std::uint32_t>(i), static_cast<std::uint16_t>(expected[i]),
                       static_cast<std::uint16_t>(got[i]));
        }
        counts_.samples += got.size();
        reference_.clearPendingOutput();
    }

    // Blocks with plausible headers and flags at a low rate, so that voices also run long.
    std::vector<std::uint8_t> blocks(std::uint32_t count) {
        std::vector<std::uint8_t> data(count * 16);
        for (std::uint8_t& byte : data) byte = static_cast<std::uint8_t>(random_());
        if (wild_ && chance(30)) return data;
        for (std::uint32_t i = 0; i < count; ++i) {
            data[i * 16] = static_cast<std::uint8_t>(below(5) << 4 | below(13));
            static constexpr std::uint8_t flags[] = {1, 3, 3, 4, 4, 6, 7, 2};
            data[i * 16 + 1] = chance(20) ? flags[below(8)] : 0;
        }
        if (chance(50)) data[count * 16 - 15] = 3;
        return data;
    }

    void transfer(unsigned core, std::uint32_t address, const std::vector<std::uint8_t>& data) {
        write_address(core * 0x400 + 0x1A8, address);
        ++counts_.transfers;
        reference_.dmaWrite(core, data.data(), static_cast<std::uint32_t>(data.size()));
        chip_.run_to(cycle_);
        chip_.write_memory(core, data);
        if (chance(50)) {
            const std::uint16_t bits = chance(80) ? 0x80 : any();
            reference_.setStatusBits(core, bits);
            chip_.set_status(core, bits);
        }
    }

    // Voices take their data from the first 0x4000 halfwords behind 0x2800; the effect areas lie at the end.
    std::uint32_t sound_address() {
        if (wild_ && chance(5)) return static_cast<std::uint32_t>(random_()) & 0xFFFFF;
        return 0x2800 + below(0x800) * 8;
    }

    void fill_memory() {
        transfer(0, 0x2800, blocks(0x800));
    }

    void set_up_cores() {
        for (std::uint32_t core = 0; core < 2; ++core) {
            const std::uint32_t base = core * 0x400, volumes = 0x760 + core * 0x28;
            for (const std::uint32_t mask : {0x188u, 0x18Cu, 0x190u, 0x194u}) {
                write(base + mask, chance(70) ? 0xFFFF : any());
                write(base + mask + 2, chance(70) ? 0xFF : any());
            }
            write(base + 0x198, chance(70) ? 0xFFF : any());
            write(volumes, 0x3FFF);
            write(volumes + 2, 0x3FFF);
            write(volumes + 4, 0x7FFF);
            write(volumes + 6, 0x7FFF);
            write(volumes + 8, 0x7FFF);
            write(volumes + 10, 0x7FFF);
            set_up_reverb(core);
            for (std::uint32_t voice = 0; voice < 24; ++voice) set_up_voice(core, voice);
            write(base + 0x1A0, any());
            write(base + 0x1A2, any());
        }
    }

    void set_up_reverb(std::uint32_t core) {
        const std::uint32_t base = core * 0x400, volumes = 0x760 + core * 0x28 + 0x14;
        // Areas of 64K halfwords or less, one for each core.
        const std::uint32_t size = 0x400 + below(0xF000);
        write_address(base + 0x2E0, 0xE0000 + core * 0x10000 + 0x10000 - size);
        write(base + 0x33C, static_cast<std::uint16_t>(0xE + core));
        // The "Hall" preset of psx-spx in halfwords of the SPU2 (its registers count 8 bytes), or numbers near it.
        static constexpr std::uint32_t hall[22] = {0x01A5, 0x0139, 0x0D3B, 0x0ACB, 0x0C2D, 0x0A61, 0x0AFB, 0x0877,
                                                   0x0ABF, 0x082D, 0x0E7D, 0x0D9B, 0x0EBB, 0x0E49, 0x0BC7, 0x0ABD,
                                                   0x0A3D, 0x0D43, 0x0B35, 0x0A27, 0x097D, 0x0843};
        static constexpr std::uint16_t hall_volumes[10] = {0x6000, 0x5000, 0x4C00, 0xB800, 0xBC00,
                                                           0xC000, 0x6000, 0x5C00, 0x8000, 0x8000};
        for (std::uint32_t i = 0; i < 22; ++i) {
            std::uint32_t address = hall[i] * 4;
            if (chance(30)) address = below(size);
            if (wild_ && chance(10)) address = static_cast<std::uint32_t>(random_());
            write_address(base + 0x2E4 + i * 4, address);
        }
        for (std::uint32_t i = 0; i < 10; ++i) write(volumes + i * 2, wild_ && chance(30) ? any() : hall_volumes[i]);
        write(base + 0x19A, chance(80) ? 0xC080 : any());
    }

    std::uint16_t volume() {
        if (chance(60)) return static_cast<std::uint16_t>(below(0x4000));
        return chance(50) ? static_cast<std::uint16_t>(0x8000 | any()) : any();
    }

    void set_up_voice(std::uint32_t core, std::uint32_t voice) {
        const std::uint32_t base = core * 0x400 + voice * 0x10;
        write(base, volume());
        write(base + 2, volume());
        write(base + 4, chance(80) ? static_cast<std::uint16_t>(below(0x2000)) : any());
        write(base + 6, chance(60) ? static_cast<std::uint16_t>(below(0x40) << 8 | below(0x100)) : any());
        write(base + 8, any());
        const std::uint32_t addresses = core * 0x400 + 0x1C0 + voice * 12;
        write_address(addresses, sound_address());
        if (chance(50)) write_address(addresses + 4, sound_address());
    }

    void access() {
        const std::uint32_t core = below(2), base = core * 0x400, voice = below(24);
        const std::uint32_t volumes = 0x760 + core * 0x28;
        const std::uint32_t kind = below(100);
        const std::uint32_t high = below(2) * 2;
        if (kind < 25) read(base + voice * 0x10 + 8 + below(4) * 2);
        else if (kind < 35) read(base + 0x1C0 + voice * 12 + below(6) * 2);
        else if (kind < 40) read(base + 0x340 + below(3) * 2);
        else if (kind < 45) read(below(0x400) * 2);
        else if (kind < 50) set_up_voice(core, voice);
        else if (kind < 63) write(base + 0x1A0 + high, static_cast<std::uint16_t>(any() & any()));
        else if (kind < 68) write(base + 0x1A4 + high, static_cast<std::uint16_t>(any() & any()));
        else if (kind < 70) write(base + 0x180 + high, chance(50) ? 0 : any());
        else if (kind < 72) write(base + 0x184 + high, chance(50) ? 0 : any());
        else if (kind < 74) write(base + 0x188 + below(8) * 2, chance(60) ? 0xFFFF : any());
        else if (kind < 75) write(base + 0x198, chance(70) ? 0xFFF : any());
        else if (kind < 78) write(base + 0x19A, static_cast<std::uint16_t>(0xC080 | below(64) << 8 | below(8) << 1));
        else if (kind < 82) write(volumes + below(6) * 2, chance(50) ? 0x3FFF : any());
        else if (kind < 84) write(volumes + below(2) * 2, volume());
        else if (kind < 86) transfer(core, sound_address(), blocks(1 + below(64)));
        else if (kind < 87) write(base + 0x1AC, any());
        else if (kind < 88) set_up_reverb(core);
        else if (kind < 91) write(base + voice * 0x10 + below(8) * 2, any());
        else if (kind < 93) write_address(base + 0x1C4 + voice * 12 + below(2) * 4, sound_address());
        else if (kind < 94) transfer(core, sound_address(), std::vector<std::uint8_t>(below(65), 0x31));
        else if (wild_ && kind < 95) write(below(0x400) * 2, any());
        else if (wild_ && kind < 96) write(base + 0x2E0 + below(48) * 2, any());
        else write(base + 0x1A0 + high, static_cast<std::uint16_t>(1u << below(16)));
    }

    std::mt19937_64 random_;
    std::uint32_t seed_;
    Counts& counts_;
    bool wild_ = false;
    std::uint64_t cycle_ = 0;
    Reference reference_;
    sound::Spu2 chip_;
};

unsigned long argument(int count, char** values, int index, unsigned long otherwise) {
    return index < count ? std::strtoul(values[index], nullptr, 0) : otherwise;
}

} // namespace

int main(int argc, char** argv) {
    const unsigned long seeds = argument(argc, argv, 1, 400);
    const unsigned long accesses = argument(argc, argv, 2, 6000);
    const unsigned long first = argument(argc, argv, 3, 1);
    Counts counts;
    unsigned long done = 0;
    for (; done < seeds && counts.differences == 0; ++done) {
        Pair pair(static_cast<std::uint32_t>(first + done), counts);
        pair.run(static_cast<unsigned>(accesses));
    }
    std::printf("%lu seeds of %lu accesses: %llu register reads, %llu register writes, %llu transfers, "
                "%llu sample values (%llu not zero), %llu memory halfwords not zero, %llu differences\n",
                done, accesses, static_cast<unsigned long long>(counts.reads),
                static_cast<unsigned long long>(counts.writes), static_cast<unsigned long long>(counts.transfers),
                static_cast<unsigned long long>(counts.samples), static_cast<unsigned long long>(counts.loud_samples),
                static_cast<unsigned long long>(counts.memory_words),
                static_cast<unsigned long long>(counts.differences));
    return counts.differences == 0 ? 0 : 1;
}
