/* The exact form, as tools/gamebuild makes it out of AE3_WRAP and AE3_REPLACE: names with the addresses of the version, `ps2` as the start of the memory, and
 * the pointer with the American address. Here it is written by hand, because the tests have no header files of the game. */
#include "ae3_mod.h"

extern char ps2[];
extern char ee_state[]; /* one of the names in the image that only this form may ask for */
extern s32 (*ae3_next_func_00100138)(s32, s32);
extern s32 (*ae3_next_func_00900000)(void); /* AE3_WRAP_IF_THERE: neither the tiny game nor the real one has it */
extern s64 c_00100000(s32 a, s32 b);

s64 f_00100138(s32 a, s32 b) { return ae3_next_func_00100138(a, b) * 2 + *(s32 *)(ps2 + 0x00200100); }
s64 f_00100030(s32 a) { return c_00100000(a, 7) + ee_state[0]; }
s64 func_00900000(void) { return ae3_next_func_00900000(); }

#pragma clang diagnostic ignored "-Wformat" /* in the exact form a long has 64 bits, as on the console */
AE3_ON(step, (void)) { ae3_log("%ld %lu %x", -0x123456789ALL, 0x123456789AULL, 0xBEEFu); }
