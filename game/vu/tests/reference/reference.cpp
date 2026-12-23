#include "reference.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_vu1.h"
#include <cstring>
#include <memory>
#include <xmmintrin.h>

namespace reference {

static void *g_context;
static void (*g_packet)(void *, const void *, uint32_t);

bool read(FILE *f, State &s)
{
    uint8_t rest[23]; // a few bits and numbers that belong to the interpreter
    static_assert(sizeof(State) == 624, "as in the file");
    return fread(&s, 1, sizeof s, f) == sizeof s && fread(rest, 1, sizeof rest, f) == sizeof rest;
}

static void load(VU1State &to, const State &s)
{
    memcpy(to.vf, s.vf, sizeof to.vf);
    for (int i = 0; i < 16; i++) to.vi[i] = (int16_t)s.vi[i];
    memcpy(to.acc, s.acc, 16);
    memcpy(&to.q, &s.q, 12);
    to.r = s.r; to.pc = s.pc; to.mac = s.mac; to.clip = s.clip; to.status = s.status;
}
static void store(const VU1State &from, State &s)
{
    memcpy(s.vf, from.vf, sizeof s.vf);
    memcpy(s.vi, from.vi, sizeof s.vi);
    memcpy(s.acc, from.acc, 16);
    memcpy(&s.q, &from.q, 12);
    s.r = from.r; s.pc = from.pc; s.mac = from.mac; s.clip = from.clip; s.status = from.status;
}

static bool go(VU1Interpreter &unit, State &state, const uint8_t *code, uint32_t code_size, uint8_t *data, uint32_t data_size, uint32_t start, uint32_t top, uint32_t itop, uint32_t cycles)
{
    static GS gs;
    load(unit.state(), state);
    const uint64_t before = unit.state().cycles;
    const unsigned control = _mm_getcsr(); // the interpreter puts back what the C library knows of, not what the caller has set
    unit.execute(const_cast<uint8_t *>(code), code_size, data, data_size, gs, nullptr, start, top, itop, cycles);
    _mm_setcsr(control);
    store(unit.state(), state);
    return unit.state().cycles - before < cycles;
}

bool run(State &state, const uint8_t *code, uint8_t *data, uint32_t start, uint32_t top, uint32_t itop, uint32_t cycles,
    void *context, void (*packet)(void *, const void *, uint32_t))
{
    static const auto unit = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU1);
    g_context = context;
    g_packet = packet;
    const bool ended = go(*unit, state, code, 0x4000, data, 0x4000, start, top, itop, cycles);
    g_packet = nullptr;
    return ended;
}
bool run_vu0(State &state, const uint8_t *code, uint8_t *data, uint32_t start)
{
    static const auto unit = std::make_unique<VU1Interpreter>(VU1Interpreter::Unit::VU0);
    return go(*unit, state, code, 0x1000, data, 0x1000, start, 0, 0, 65536);
}

char kind(const uint8_t *code)
{
    uint32_t w[2];
    memcpy(w, code, 8);
    if (w[1] & 0x40000000) return 'A';                  // starts with an end
    return (w[0] & 0x7FF) == 0x6BC ? 'B' : 'C';         // starts with XTOP
}

} // namespace reference

void GS::processGIFPacket(const uint8_t *data, uint32_t bytes)
{
    if (reference::g_packet) reference::g_packet(reference::g_context, data, bytes);
}
