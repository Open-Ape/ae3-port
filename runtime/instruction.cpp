#include "instruction.h"

#include <cstring>
#include <memory>
#include <stdexcept>
#include <unordered_map>

extern "C" void ae3_carry_out(ae3::Interrupted *, ae3::Vector *, const void *code);
extern "C" void ae3_carried_out();
extern "C" void ae3_replaced();
extern "C" std::uint64_t ae3_replaced_entry, ae3_replaced_by;

namespace ae3 {
namespace {

// Behind the entry points, like the places in faults.cpp: the operand, and the copies of the instructions.
constexpr Range operand_page{0x06032000, 0x06033000};
constexpr Range copies{0x06033000, 0x06043000};
constexpr std::uint32_t copy_size = 48, call_at = 40; // in the room of each copy: the call that a replaced instruction leads to
constexpr std::uint32_t way_at = 0;                    // the first room has the jump to call.S, which lies too far away for a call

std::unordered_map<Address, std::unique_ptr<Place>> made; // by the address of the original
std::vector<Place *> in_order;                            // room number - 1

void write_far_jump(std::uint8_t *to, void (*target)())
{
    const std::uint8_t far_jump[6] = {0xFF, 0x25, 0, 0, 0, 0}; // jmp [the 8 bytes behind it]
    std::memcpy(to, far_jump, 6);
    std::memcpy(to + 6, &target, 8);
}

void write_call(std::uint8_t *to, Address from, Address target)
{
    const std::uint32_t distance = target - (from + 5);
    *to = 0xE8;
    std::memcpy(to + 1, &distance, 4);
}

// The operand of an instruction that starts with 0F
bool decode_long(const std::uint8_t *code, std::uint32_t &n, Instruction &r, std::uint32_t whole, bool half, std::uint8_t repeat)
{
    const std::uint32_t scalar = repeat == 0xF3 ? 4 : repeat == 0xF2 ? 8 : 16;
    const std::uint8_t opcode = code[n++];
    r.loads = true;
    r.size = 16;
    if (opcode == 0x38) {
        static constexpr std::uint8_t widened[6] = {8, 4, 2, 8, 4, 8}; // pmovsx.., pmovzx..
        const std::uint8_t second = code[n++];
        if ((second & 0xE8) == 0x20 && (second & 7) < 6)
            r.size = widened[second & 7];
        return half;
    }
    if (opcode == 0x3A) {
        const std::uint8_t second = code[n++];
        r.constant = 1;
        switch (second) {
        case 0x14: case 0x15: case 0x16: case 0x17: // pextrb, pextrw, pextrd, extractps
            r.loads = false;
            r.stores = true;
            r.size = second == 0x14 ? 1 : second == 0x15 ? 2 : second == 0x16 ? whole : 4;
            break;
        case 0x20: r.size = 1; break;
        case 0x21: r.size = 4; break;
        case 0x22: r.size = whole; break;
        default: break;
        }
        return half;
    }
    const auto stores = [&](std::uint32_t size) {
        r.loads = false;
        r.stores = true;
        r.size = size;
        return true;
    };
    switch (opcode) {
    case 0x10: r.size = scalar; return true;
    case 0x11: return stores(scalar);
    case 0x12: case 0x16: r.size = 8; return !repeat;
    case 0x13: case 0x17: case 0xD6: return stores(8);
    case 0x29: case 0x2B: case 0x7F: case 0xE7: return stores(16);
    case 0x28: case 0x6F: return true;
    case 0x2E: case 0x2F: r.size = half ? 8 : 4; return true;
    case 0x6E: r.size = whole; return half;
    case 0x7E:
        if (repeat != 0xF3)
            return stores(whole);
        r.size = 8;
        return true;
    case 0xB6: case 0xBE: r.size = 1; return true;
    case 0xB7: case 0xBF: r.size = 2; return true;
    case 0xAF: case 0xA3: r.size = whole; return true;
    case 0xAB: case 0xB3: case 0xBB: case 0xB1: case 0xC1:
        r.size = whole;
        r.stores = true;
        return true;
    case 0xBA:
        r.size = whole;
        r.constant = 1;
        r.stores = ((code[n] >> 3) & 7) != 4; // bt only looks
        return true;
    case 0xC3: return stores(whole);
    case 0xC4: r.size = 2; r.constant = 1; return true;
    case 0x70: case 0xC2: case 0xC6: r.constant = 1; return true;
    default: break;
    }
    if ((opcode & 0xF0) == 0x40) { // cmov
        r.size = whole;
        return true;
    }
    if ((opcode & 0xF0) == 0x90)
        return stores(1);
    if (opcode >= 0x51 && opcode <= 0x5F) {
        r.size = scalar;
        return true;
    }
    return half && ((opcode >= 0x60 && opcode <= 0x6D) || (opcode >= 0x74 && opcode <= 0x76) || opcode >= 0xD1);
}

} // namespace

bool decode(const std::uint8_t *code, Instruction &r)
{
    r = {};
    std::uint32_t n = 0;
    bool half = false, wide = false;
    std::uint8_t repeat = 0;
    for (; code[n] == 0x66 || code[n] == 0x67 || code[n] == 0xF2 || code[n] == 0xF3; n++) {
        if (code[n] == 0x66)
            half = true;
        else if (code[n] != 0x67)
            repeat = code[n];
        if (n == 4)
            return false;
    }
    if ((code[n] & 0xF0) == 0x40)
        wide = code[n++] & 8;
    const std::uint32_t whole = wide ? 8 : half ? 2 : 4;
    const std::uint8_t opcode = code[n++], extension = (opcode == 0x0F ? 0 : code[n] >> 3) & 7;
    if (opcode == 0x0F) {
        if (!decode_long(code, n, r, wide ? 8 : half && code[n] != 0x6E && code[n] != 0x7E && code[n] != 0x3A ? 2 : 4, half, repeat))
            return false;
    } else {
        r.size = opcode & 1 ? whole : 1;
        const std::uint32_t number = whole == 2 ? 2 : 4; // the size of a constant that is not a byte
        if (opcode < 0x40 && (opcode & 7) < 4) {
            r.loads = true;
            r.stores = !(opcode & 2) && (opcode & 0x38) != 0x38;
        } else if (opcode == 0x63) {
            r.loads = true;
            r.size = 4;
        } else if (opcode == 0x69 || opcode == 0x6B) {
            r.loads = true;
            r.constant = opcode == 0x69 ? number : 1;
        } else if (opcode == 0x80 || opcode == 0x81 || opcode == 0x83) {
            r.loads = true;
            r.stores = extension != 7;
            r.constant = opcode == 0x81 ? number : 1;
        } else if (opcode == 0x84 || opcode == 0x85 || opcode == 0x8A || opcode == 0x8B) {
            r.loads = true;
        } else if (opcode == 0x86 || opcode == 0x87) {
            r.loads = r.stores = true;
        } else if (opcode == 0x88 || opcode == 0x89) {
            r.stores = true;
        } else if (opcode == 0xC6 || opcode == 0xC7) {
            r.stores = true;
            r.constant = opcode == 0xC7 ? number : 1;
        } else if (opcode == 0xC0 || opcode == 0xC1 || (opcode >= 0xD0 && opcode <= 0xD3)) {
            r.loads = r.stores = true;
            r.constant = opcode < 0xD0;
        } else if (opcode == 0xF6 || opcode == 0xF7) {
            r.loads = true;
            r.stores = extension == 2 || extension == 3;
            r.constant = extension > 1 ? 0 : opcode == 0xF7 ? number : 1;
        } else if (opcode >= 0xFE && extension < 2) {
            r.loads = r.stores = true;
        } else {
            return false;
        }
    }
    const std::uint8_t form = code[n], mode = form >> 6, base = form & 7;
    if (mode == 3)
        return false;
    r.start = n;
    r.operand = 1 + (base == 4) + (mode == 1 ? 1 : mode == 2 ? 4 : 0);
    if (mode == 0 && (base == 5 || (base == 4 && (code[n + 1] & 7) == 5)))
        r.operand += 4;
    return true;
}

Place *place_of(Address address)
{
    const auto found = made.find(address);
    if (found != made.end())
        return found->second.get();
    auto place = std::make_unique<Place>();
    place->address = address;
    const auto *code = at<const std::uint8_t>(address);
    if (!decode(code, place->instruction))
        return nullptr;
    if (made.empty()) {
        commit(operand_page, Access::read_write);
        commit(copies, Access::read_write);
        write_far_jump(at(copies.start + way_at), ae3_replaced);
    }
    place->copy = copies.start + copy_size * static_cast<std::uint32_t>(made.size() + 1);
    if (place->copy + copy_size > copies.end)
        throw std::runtime_error("There is no room for another instruction that uses the hardware.");
    const Instruction &i = place->instruction;
    const std::uint8_t form = code[i.start];
    // Most of them are a plain MOV between the hardware and a register, of 4 or 8 bytes and without other prefixes. It leaves the flags alone, so
    // carry_out() only has to move the value and needs no copy. Not for the stack pointer, which the copy would see differently.
    const auto opcode = code[i.start - 1];
    if ((opcode == 0x8B || opcode == 0x89) && (i.start == 1 || (i.start == 2 && (code[0] & 0xF0) == 0x40))) {
        static constexpr std::uint64_t Interrupted::*registers[] = {
            &Interrupted::rax, &Interrupted::rcx, &Interrupted::rdx, &Interrupted::rbx, nullptr, &Interrupted::rbp, &Interrupted::rsi, &Interrupted::rdi,
            &Interrupted::r8, &Interrupted::r9, &Interrupted::r10, &Interrupted::r11, &Interrupted::r12, &Interrupted::r13, &Interrupted::r14, &Interrupted::r15};
        place->move = registers[(form >> 3 & 7) + (i.start == 2 && (code[0] & 4) ? 8 : 0)];
    }
    if ((form & 0xC7) == 0x04 && code[i.start + 1] == 0x25) // no register in the address
        std::memcpy(&place->fixed, code + i.start + 2, 4);
    // Sony's library waits for the DMA with TEST dword ptr [register], constant: seven bytes, enough for a call as well. Only the form
    // without an offset, and without a prefix for the registers from r8 on.
    if (code[0] == 0x67 && code[1] == 0xF7 && form < 8 && i.operand == 1) {
        static constexpr std::uint64_t Interrupted::*bases[] = {&Interrupted::rax, &Interrupted::rcx, &Interrupted::rdx, &Interrupted::rbx,
                                                               nullptr, nullptr, &Interrupted::rsi, &Interrupted::rdi};
        place->base = bases[form];
        std::memcpy(place->original, code, i.length());
    }
    std::uint8_t text[copy_size];
    std::memset(text, 0xCC, sizeof text);
    std::memcpy(text, code, i.start);
    for (std::uint32_t n = 0; n < i.start; n++)
        if ((text[n] & 0xF0) == 0x40 && (n == 0 || text[n - 1] == 0x66 || text[n - 1] == 0x67 || text[n - 1] == 0xF2 || text[n - 1] == 0xF3)) {
            text[n] &= 0xFC; // no registers in the address any more
            break;
        } else if (text[n] != 0x66 && text[n] != 0x67 && text[n] != 0xF2 && text[n] != 0xF3) {
            break;
        }
    std::uint32_t used = i.start;
    text[used++] = static_cast<std::uint8_t>((form & 0x38) | 4);
    text[used++] = 0x25; // an address without registers
    std::memcpy(text + used, &operand_page.start, 4);
    used += 4;
    std::memcpy(text + used, code + i.start + i.operand, i.constant);
    used += i.constant;
    write_far_jump(text + used, ae3_carried_out);
    if (used + 14 > call_at)
        return nullptr;
    write_call(text + call_at, place->copy + call_at, copies.start + way_at);
    protect(copies, Access::read_write);
    std::memcpy(at(place->copy), text, sizeof text);
    protect(copies, Access::execute);
    in_order.push_back(place.get());
    return made.emplace(address, std::move(place)).first->second.get();
}

const std::vector<Place *> &places() { return in_order; }

void carry_out(const Place &place, Interrupted &registers, Vector *vectors, const ReadOperand &read, const WriteOperand &write)
{
    const Instruction &i = place.instruction;
    if (place.move) {
        auto &value = registers.*place.move;
        if (i.loads) {
            std::uint64_t loaded = 0; // 4 bytes clear the upper half of the register
            read(&loaded, i.size);
            value = loaded;
        }
        registers.rip += i.length();
        if (i.stores)
            write(&value, i.size);
        return;
    }
    if (i.loads)
        read(at(operand_page.start), i.size);
    ae3_carry_out(&registers, vectors, at(place.copy));
    registers.rip += i.length();
    if (i.stores)
        write(at(operand_page.start), i.size);
}

static void write_instruction(Place &place, const std::uint8_t *text)
{
    const auto length = place.instruction.length();
    const Range pages{place.address & ~0xFFFu, (place.address + length + 0xFFF) & ~0xFFFu};
    protect(pages, Access::read_write);
    std::memcpy(at(place.address), text, length);
    protect(pages, Access::execute);
}

void restore(Place &place)
{
    write_instruction(place, place.original);
    place.replaced = false;
}

void replace(Place &place)
{
    const std::uint32_t length = place.instruction.length();
    if (place.replaced || (!place.fixed && !place.base) || length < 5)
        return;
    std::uint8_t text[16];
    std::memset(text, 0xCC, sizeof text); // nothing comes back to these bytes
    write_call(text, place.address, place.copy + call_at);
    write_instruction(place, text);
    place.replaced = true;
}

void on_replaced(Entry function) { ae3_replaced_entry = add_entry(function); }

Place &replaced_place() { return *in_order[(static_cast<Address>(ae3_replaced_by) - copies.start) / copy_size - 1]; }

} // namespace ae3
