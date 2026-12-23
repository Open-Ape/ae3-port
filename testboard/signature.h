#pragma once
// Where the arguments and the result of a function travel, on the PS2 and here. docs/calling-convention.md has the rules.
//
// An image that is built by these rules has fixed places, and game.json names them ("in", "out"): a0 to a3, t0 and t1 are rdi, rsi,
// rdx, rcx, r8, r9; t2 and t3 are the first two words on the stack; f12 to f19 are the lowest floats of xmm0 to xmm7; bits 64 to
// 127 of a general register are the upper half of the vector register with the same number.
//
// Older images follow the compiler for the PC. There the places have to be found from the type ("i32 (ptr, float, i128)"), and
// structures are not understood.
#include "image.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace board {

enum class Kind : std::uint8_t { nothing, i1, i8, i16, i32, i64, pointer, i128, f32, f64, vector, other };

struct Argument {
    enum class Row : std::uint8_t { whole, real, stack };
    static constexpr std::uint8_t on_stack = 32;
    Kind kind;
    Row row;               // here: which row,
    std::uint8_t number;   // and which register of it or which 8 bytes on the stack (with fixed places: 0 to 7 for a0 to t3)
    std::uint8_t ps2;      // there: number of the general register, of the FPU register if kind is f32, or on_stack + n
    bool used = true;      // false: the function never looks at it, so it does not matter what a caller passes
    bool place = false;    // the address where the function writes its result, a structure
};

struct Signature {
    Kind result = Kind::other;
    std::vector<Argument> arguments;
    std::uint32_t stack_words = 0; // here
    std::uint32_t ps2_stack = 0;   // the same on the PS2
    bool variable = false;    // more arguments may follow
    bool understood = true;
    bool fixed_places = false;
    bool leaves = false;      // no result of its own, but v0 and f0 are as the last call in it has left them ("left" in game.json)
};

Signature read_signature(const ae3::Function &function);

} // namespace board
