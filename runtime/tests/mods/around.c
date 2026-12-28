/* Goes around a function of the tiny game (../game.c) that gives back the first of its two arguments. func_00100130 calls it. */
#include "ae3_mod.h"

AE3_WRAP(s32, func_00100138, (s32 a, s32 b)) { return AE3_NEXT(func_00100138)(a, b) + 1; }
