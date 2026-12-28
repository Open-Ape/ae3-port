/* Takes the place of two functions of the tiny game, and calls two others: one over its address, and one that no version has */
#include "ae3_mod.h"

extern s32 func_00100000(s32 a, s32 b);          /* a - b */
extern s32 func_00900000(void) __attribute__((weak));
extern s32 D_00200100;
extern s32 D_00200104[];

AE3_REPLACE(s32, func_00100130, (s32 a)) { return a * D_00200100 + (func_00900000 ? 1000 : 0); }
AE3_REPLACE(s32, func_00100030, (s32 a))
{
    s32 (*const minus)(s32, s32) = func_00100000;
    return minus(a, D_00200104[1]);
}
