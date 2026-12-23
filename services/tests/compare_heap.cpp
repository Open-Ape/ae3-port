// usage: compare_heap <SYSMEM from IOPRP300.IMG> : the heap against Sony's allocator, run by the interpreter of ps2xIOP.
#include "check.h"
#include "heap.h"

#include "emulator/core/iop_cpu.h"
#include "emulator/core/iop_memory.h"
#include "emulator/services/iop_module_loader.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>
#include <vector>

namespace {

using namespace ps2x::iop::detail;
using services::Heap;

// Calls functions of the module directly: ps2xIOP answers the calls of other modules to SYSMEM itself.
class Original {
public:
    explicit Original(const char* file) : cpu_(memory_) {
        memory_.reset();
        std::ifstream input(file, std::ios::binary);
        const std::vector<std::uint8_t> image{std::istreambuf_iterator<char>(input), {}};
        const auto loaded = IopModuleLoader::load(image, memory_, 0x10000);
        CHECK(loaded);
        base_ = loaded.base;
        (void)call(0x60, memory_end); // its start: takes the memory from its own end to here
    }
    static constexpr std::uint32_t memory_end = 0x1F0000;

    std::uint32_t allocate(std::uint32_t place, std::uint32_t size, std::uint32_t at) { return call(0x380, place, size, at); }
    std::uint32_t release(std::uint32_t address) { return call(0x408, address); }
    std::uint32_t largest_free() { return call(0x244); }
    std::uint32_t all_free() { return call(0x2E8); }
    std::uint32_t top(std::uint32_t address) { return call(0x488, address); }
    std::uint32_t size(std::uint32_t address) { return call(0x50C, address); }

private:
    std::uint32_t call(std::uint32_t function, std::uint32_t a0 = 0, std::uint32_t a1 = 0, std::uint32_t a2 = 0) {
        constexpr std::uint32_t back = 0x1FFF00;
        IopCpuState state{};
        state.pc = base_ + function;
        state.gpr[4] = a0;
        state.gpr[5] = a1;
        state.gpr[6] = a2;
        state.gpr[29] = 0x1FFE00;
        state.gpr[31] = back;
        for (int steps = 0; state.pc != back; ++steps) {
            CHECK(steps < 1000000);
            (void)cpu_.executeInstruction(state);
        }
        return state.gpr[2];
    }

    IopMemory memory_;
    IopCpuCore cpu_;
    std::uint32_t base_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: compare_heap <SYSMEM>\n");
        return 2;
    }
    unsigned long long calls = 0, differences = 0;
    for (unsigned seed = 1; seed <= 200; ++seed) {
        Original original(argv[1]);
        // The original keeps its list in the memory that it gives out, in pieces of 31 blocks, and takes one more when that is
        // full. Ours does not, so the test stays below that.
        const std::uint32_t begin = Original::memory_end - original.all_free();
        CHECK(original.largest_free() == original.all_free());
        Heap heap(begin, Original::memory_end);
        std::mt19937 random(seed);
        std::vector<std::uint32_t> used;
        const auto same = [&](std::uint32_t ours, std::uint32_t theirs) {
            ++calls;
            if (ours == theirs) return;
            if (++differences < 20) std::printf("seed %u, call %llu: ours %x, original %x\n", seed, calls, ours, theirs);
        };
        for (int i = 0; i < 2000; ++i) {
            if (used.size() < 12 && random() % 2) {
                const std::uint32_t place = random() % 8 ? random() % 3 : random();
                const std::uint32_t size = random() % 20 == 0 ? 0 : random() % 0x30000;
                std::uint32_t at = begin + random() % (Original::memory_end - begin);
                if (random() % 4) at &= ~0xFFu;
                const auto theirs = original.allocate(place, size, at);
                same(heap.allocate(static_cast<Heap::Place>(place), size, at), theirs);
                if (theirs) used.push_back(theirs);
            } else {
                std::uint32_t address = begin + random() % (Original::memory_end - begin);
                std::size_t victim = used.size();
                if (!used.empty() && random() % 4) address = used[victim = random() % used.size()];
                const auto theirs = original.release(address);
                same(heap.release(address) ? 0 : 0xFFFFFFFF, theirs);
                if (theirs == 0) std::erase(used, address);
            }
            same(heap.largest_free(), original.largest_free());
            same(heap.all_free(), original.all_free());
            const std::uint32_t address = begin + random() % (Original::memory_end - begin);
            const Heap::Block* block = heap.block_at(address);
            const std::uint32_t is_free = block->used ? 0 : 0x80000000;
            same(block->address | is_free, original.top(address));
            same(block->size | is_free, original.size(address));
        }
    }
    std::printf("%llu calls compared, %llu differences\n", calls, differences);
    return differences != 0;
}
