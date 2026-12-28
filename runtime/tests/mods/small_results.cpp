// Results that are smaller than a register, in C++. The game reads the whole one behind a call, so all 64 bits have to be right.
#include "ae3_mod.h"

AE3_REPLACE(bool, func_00100130, (s32 a)) { return a > 4; }
AE3_REPLACE(u8, func_00100138, (s32 a, s32)) { return a + 200; }
AE3_REPLACE(s16, func_00100060, (const s32 *)) { return -7; }
AE3_REPLACE(u32, func_00100030, (s32)) { return ~0u; } // -1, as on the console
AE3_WRAP_IF_THERE(bool, func_00900000, (void)) { return AE3_NEXT(func_00900000)(); } // neither the tiny game nor the real one has it
