#include "vector_programs.h"

#include "bytes.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>

// Behind the standard headers, and ee.h first: see msvc/vector_types.h.
#include "ee.h"
#include "vu1_common.h"
#include "jacket.h"

namespace renderer {
namespace {

[[noreturn]] void fail(const char* where, const char* why, std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, " 0x%x", value);
    throw std::runtime_error(std::string("vector program: ") + where + ": " + why + text);
}

enum class Program { unknown, model, particles, movie };

struct Part {
    std::uint16_t address, size;
};

// Where a program's code lies, and its sum. The parts between them keep what an earlier program left there.
constexpr Part model_parts[] = {
    {0x0000, 0x198}, {0x01C8, 0x118}, {0x0330, 0x230}, {0x05B0, 0x078}, {0x0640, 0x4A0}, {0x0AF0, 0x048}, {0x0B40, 0x0F8},
    {0x0C80, 0x040}, {0x0CD0, 0x390}, {0x1090, 0x4A8}, {0x15E0, 0x138}, {0x1720, 0x1D8}, {0x1900, 0x148}, {0x1A68, 0x1C0},
    {0x1C48, 0x1F8}, {0x1E50, 0x080}, {0x1EE0, 0x0C8}, {0x1FE0, 0x228}, {0x2210, 0x228}, {0x2440, 0x1B8}, {0x2670, 0x1B0},
    {0x28A0, 0x6D0}, {0x3160, 0x118}, {0x32A0, 0x1B8}, {0x3480, 0x3D0}, {0x3890, 0x2E0}};
constexpr Part particle_parts[] = {{0x0000, 0xE00}};
constexpr Part movie_parts[] = {{0x0000, 0x1048}};

struct Known {
    Program program;
    std::span<const Part> parts;
    std::uint64_t sum;
};
constexpr Known known[] = {{Program::model, model_parts, 0xDC4282129BA3FAC1u},
                           {Program::particles, particle_parts, 0x28AB3CEFF99DF1D0u},
                           {Program::movie, movie_parts, 0xD796937F7EAAA6F4u}};

std::uint64_t sum_of(std::span<const std::uint8_t> code, std::span<const Part> parts) {
    std::uint64_t sum = 0;
    for (const auto part : parts)
        for (std::uint32_t at = part.address; at < std::uint32_t{part.address} + part.size; at += 8)
            sum = (sum ^ load<std::uint64_t>(code.data() + at)) * 0x100000001B3u;
    return sum;
}

// All programs begin at address 0, so at most one is complete at a time.
Program recognise(std::span<const std::uint8_t> code) {
    for (const auto& k : known)
        if (sum_of(code, k.parts) == k.sum) return k.program;
    return Program::unknown;
}

// The programs truncate, and in the fast form they count on denormals being zero. The caller's mode comes back at the
// end, also after an exception, and while a packet is out.
#ifdef VU_AS_RECORDED
constexpr unsigned program_mode = 0x6000;
#else
constexpr unsigned program_mode = 0xE040;
#endif
struct FloatMode {
    unsigned before = _mm_getcsr();
    unsigned inside = before | program_mode;
    FloatMode() { _mm_setcsr(inside); }
    ~FloatMode() { _mm_setcsr(before); }
    FloatMode(const FloatMode&) = delete;
    FloatMode& operator=(const FloatMode&) = delete;
};

struct Way { // of a packet
    Packets& packets;
    const FloatMode& mode;
};

void send_packet(void* context, const void* data, std::uint32_t bytes) {
    const auto& way = *static_cast<const Way*>(context);
    _mm_setcsr(way.mode.before);
    way.packets.feed(Path::program, {static_cast<const std::uint8_t*>(data), bytes});
    _mm_setcsr(way.mode.inside);
}

} // namespace

struct VectorPrograms::State {
    vu::Movie movie{};
    std::unique_ptr<vu::Jacket> jacket;
    Program program = Program::unknown;
    bool changed = true; // the code, since `program` was found
};

VectorPrograms::VectorPrograms(std::span<const std::uint8_t> code, std::span<std::uint8_t> data, Packets& packets, bool jacket)
    : code_(code.begin(), code.end()), data_(data), packets_(packets), state_(std::make_unique<State>()) {
    if (code.size() > code_size) throw std::runtime_error("vector program: more code than VU1 has memory");
    if (data.size() != sizeof(vu::Memory) || reinterpret_cast<std::uintptr_t>(data.data()) % alignof(vu::Memory))
        throw std::runtime_error("vector program: the data memory must have 16 KB and begin at a multiple of 16");
    code_.resize(code_size);
    if (jacket) state_->jacket = std::make_unique<vu::Jacket>();
}
VectorPrograms::~VectorPrograms() = default;

VectorPrograms::VectorPrograms(const VectorPrograms& from, std::span<std::uint8_t> data, Packets& packets)
    : VectorPrograms(from.code_, data, packets, from.state_->jacket != nullptr) {
    state_->movie = from.state_->movie;
    state_->program = from.state_->program;
    state_->changed = from.state_->changed;
    if (state_->jacket) *state_->jacket = *from.state_->jacket;
}

void VectorPrograms::upload(std::uint32_t address, std::span<const std::uint8_t> code) {
    if (address > code_size || code.size() > code_size - address) fail("upload", "past the end of the memory, address", address);
    std::ranges::copy(code, code_.begin() + address);
    state_->changed = true;
}

void VectorPrograms::restore(std::span<const std::array<std::uint32_t, 4>, 32> registers) {
    const auto get = [&](unsigned number) {
        ee_v4 v;
        std::memcpy(&v, registers[number].data(), sizeof v);
        return v;
    };
    state_->movie = {get(30), get(26), get(24), get(27), get(28), get(29)};
}

// No program reads ITOP.
void VectorPrograms::start(std::uint32_t address, std::uint32_t top, std::uint32_t) {
    if (state_->changed) { // several uploads make one program, so it is looked at only here
        state_->program = recognise(code_);
        state_->changed = false;
    }
    auto& memory = *reinterpret_cast<vu::Memory*>(data_.data());
    const FloatMode mode;
    Way way{packets_, mode};
    const vu::Output output{&way, send_packet, state_->jacket.get(), moved_};
    switch (state_->program) {
    case Program::model:
        if (address == 0x0008 || address == 0x0040) return vu::vu1_model(memory, output, top, address == 0x0040);
        fail("model renderer", "no start at address", address);
    case Program::particles:
        if (address == 0x0A18) address = 0x0A20; // the game starts there too; the instruction before the third program is empty (both halves 0)
        if (address == 0x0000 || address == 0x04A0 || address == 0x0A20)
            return vu::vu1_particles(memory, output, top, static_cast<vu::Particles>(address));
        fail("particles", "no start at address", address);
    case Program::movie:
        if (address == 0x0000) return state_->movie.setup(memory);
        if (address == 0x0048) packets_.woven_film(); // the game takes this start for films whose colours belong to one field each
        if (address == 0x0048 || address == 0x0848) return state_->movie.block(memory, output, top, address == 0x0848);
        fail("movie", "no start at address", address);
    case Program::unknown: break;
    }
    fail("unknown code in the program memory", "started at address", address);
}

// The game starts every program by its address. Where the originals would go on after their end is not known here.
void VectorPrograms::resume(std::uint32_t top, std::uint32_t) {
    fail("resume", "the list continues a program that has ended (MSCNT), top", top);
}

} // namespace renderer

// ---- in the place of game/vu/vu_common.cpp, whose stop() ends the process

namespace vu {

void stop(const char* where, const char* why, uint32_t value) { renderer::fail(where, why, value); }

// A packet ends with the tag that has bit 15. One that reaches past the end of the memory goes on at its start.
void send(const Memory& memory, const Output& output, int address) {
    constexpr std::uint32_t words = 1024;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&memory);
    const auto first = static_cast<std::uint32_t>(address) % words;
    std::uint32_t size = 0;
    for (bool last = false; !last;) {
        if (size >= words) stop("send", "a packet without an end at address", first);
        const auto tag = renderer::load<std::uint64_t>(bytes + (first + size) % words * 16);
        const auto loops = static_cast<std::uint32_t>(tag & 0x7FFF);
        const auto format = tag >> 58 & 3;
        const auto registers = tag >> 60 ? static_cast<std::uint32_t>(tag >> 60) : 16u;
        size += 1 + (format == 0 ? loops * registers : format == 1 ? (loops * registers + 1) / 2 : loops);
        last = tag & 0x8000;
    }
    if (first + size <= words) return output.packet(output.context, bytes + first * 16, size * 16);
    if (size > words) stop("send", "a packet larger than the memory at address", first);
    alignas(16) std::uint8_t joined[sizeof(Memory)];
    const auto part = (words - first) * 16;
    std::memcpy(joined, bytes + first * 16, part);
    std::memcpy(joined + part, bytes, size * 16 - part);
    output.packet(output.context, joined, size * 16);
}

} // namespace vu
