// The programs of the PS2's two vector units, as C++ functions. README.md explains the data they work on.
#ifndef VU_H
#define VU_H

#include "ee_state.h"

namespace vu {

// Data memory of VU1: 1,024 words of 128 bits. An address is a number of such a word and wraps around.
struct Memory { ee_v4 word[1024]; };

struct Jacket; // jacket.h
// Where a program puts its packets for the graphics chip. `data` is valid only during the call.
struct Output {
    void *context;
    void (*packet)(void *context, const void *data, uint32_t bytes);
    Jacket *jacket = nullptr;
    // A picture between two steps of the game: the camera and the things are not quite where they were when the game has decided what reaches out
    // of the picture and has to be clipped. So the model renderer looks again.
    bool moved = false;
};

// ---- VU0, called by the game's own code with "vcallms". Input and output are the registers in ee_state.
void vu0_transform_four();       // 0x000: vf8-vf11 = matrix vf4-vf7 times vf8-vf11
void vu0_skin();                 // 0x088
void vu0_bone();                 // 0x0F0
void vu0_box_in_view();          // 0x348
void vu0_box_out_of_view();      // 0x4B0
void vu0_skin_other();           // 0xCD0
void vu0_call(uint32_t address); // by the address in the vcallms instruction

// ---- VU1. `top` is the start of the input buffer that the VIF has just filled (its register TOP).

// The main renderer works through a list of commands. `single`: only the first one (start address 0x0040 instead of 0x0008).
void vu1_model(Memory &memory, const Output &output, uint32_t top, bool single);

// Rain, snow and dust. The three start addresses are three kinds of picture.
enum class Particles { Lines = 0x0000, LongLines = 0x04A0, Flakes = 0x0A20 };
void vu1_particles(Memory &memory, const Output &output, uint32_t top, Particles kind);

// Movie pictures to RGB. `setup` reads the constants (start address 0x0000); they stay for all following blocks.
struct Movie {
    ee_v4 buffers, tag, bias, y, cb, cr;
    void setup(const Memory &memory);
    void block(Memory &memory, const Output &output, uint32_t top, bool field); // 0x0048, field: 0x0848
};

// Ends the program with a message. Called for input that no routine here can handle.
[[noreturn]] void stop(const char *where, const char *why, uint32_t value);

} // namespace vu

#endif
