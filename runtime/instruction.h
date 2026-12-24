#pragma once
// One instruction of the game that has a hardware register as its operand: what it does, and a way to carry it out with a value
// that somebody else supplies.
#include "call.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace ae3 {

struct Instruction {
    std::uint32_t start = 0;   // bytes before the form byte: prefixes and opcode
    std::uint32_t operand = 0; // the form byte and what belongs to the address
    std::uint32_t constant = 0;
    std::uint32_t size = 0;    // of the operand in memory
    bool loads = false, stores = false;
    std::uint32_t length() const { return start + operand + constant; }
};

// False: an instruction that compilers do not use for this.
bool decode(const std::uint8_t *code, Instruction &result);

// A place in the game's code that uses hardware registers, with a copy of its instruction.
struct Place {
    Address address;         // of the instruction
    Address copy;
    Instruction instruction;
    Address fixed = 0;       // the register, if the instruction has its address as a number
    std::uint64_t Interrupted::*base = nullptr; // or the pointer to it, if the instruction is a test through one
    std::uint8_t original[16]{};                // of such a test, for restore()
    bool replaced = false;
    std::uint64_t uses = 0;  // that came through a replaced instruction
    std::uint64_t Interrupted::*move = nullptr; // the register on the other side, if the instruction is a plain MOV of 4 or 8 bytes
};
// The place of an instruction; it is made when it is not known yet. Null: an instruction that is not possible here.
Place *place_of(Address instruction);
const std::vector<Place *> &places(); // all of them so far, in the order in which they were found

// Carries out the instruction at registers.rip: gets its operand from `read`, runs it, and gives the result to `write`. Goes on
// behind it.
using ReadOperand = std::function<void(void *to, std::uint32_t size)>;
using WriteOperand = std::function<void(const void *from, std::uint32_t size)>;
void carry_out(const Place &place, Interrupted &registers, Vector *vectors, const ReadOperand &read, const WriteOperand &write);

// An exception for each access is slow. An instruction that has the address of the register as a number has at least 7 bytes, and so has a test through
// a pointer. There is room for a call: from then on it enters the function given to on_replaced(), with struct Interrupted as after an exception;
// replaced_place() is where it was. restore() puts a test back when its pointer leads to ordinary memory.
void replace(Place &place);
void restore(Place &place);
void on_replaced(Entry function);
Place &replaced_place();

} // namespace ae3
