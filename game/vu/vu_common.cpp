#include "vu1_common.h"
#include <cstdio>
#include <cstdlib>

namespace vu {

void stop(const char *where, const char *why, uint32_t value)
{
    std::fprintf(stderr, "vector program: %s: %s (%u, 0x%X)\n", where, why, value, value);
    std::abort();
}

void send(const Memory &memory, const Output &output, int address)
{
    const Data data = {const_cast<Memory &>(memory)};
    int words = 0;
    for (bool last = false; !last;) {
        const v4 tag = data[address + words];
        const uint32_t low = bits_of(tag, X), high = bits_of(tag, Y);
        const uint32_t loops = low & 0x7FFF, format = (high >> 26) & 3, registers = high >> 28 ? high >> 28 : 16;
        const uint32_t size = format == 0 ? loops * registers : format == 1 ? (loops * registers + 1) / 2 : loops;
        words += 1 + (int)size;
        last = (low >> 15) & 1;
        if (words > 4096) stop("send", "a packet without an end at address", (uint32_t)address & 1023);
    }
    const int start = address & 1023;
    if (start + words <= 1024) {
        output.packet(output.context, &memory.word[start], (uint32_t)words * 16);
        return;
    }
    static thread_local ee_v4 joined[4097]; // the packet goes on at the start of the memory
    for (int i = 0; i < words; i++) joined[i] = data[address + i];
    output.packet(output.context, joined, (uint32_t)words * 16);
}

} // namespace vu
