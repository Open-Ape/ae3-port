/* Goes around a function that no mod may have, neither in the tiny game nor in the real one (tools/modkit/closed.txt) */
#include "ae3_mod.h"

AE3_WRAP(s32, func_00100000, (s32 a, s32 b)) { return AE3_NEXT(func_00100000)(a, b); }
