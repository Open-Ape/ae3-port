/* Everything that can go wrong in the code of a mod. func_00100130(a) of the tiny game comes here with that number, and with other numbers nothing happens. */
#include "ae3_mod.h"

static const s32 constant = 5;
static volatile s32 variable;
extern s32 func_00100060(const s32 *place); /* reads there */
extern s32 func_00100070(void *function);   /* calls it */

static s32 deeper(s32 depth)
{
    volatile char room[3000];
    room[depth & 7] = 1;
    return depth < 0 ? 0 : deeper(depth + 1) + room[depth & 7];
}

extern s32 last_of_all(s32 a); /* below, so that nothing comes behind it */

AE3_WRAP(s32, func_00100138, (s32 a, s32 b))
{
    switch (a) {
    case 11: *(volatile s32 *)0x40000000 = 1; break;
    case 12: return *(volatile s32 *)0x40000000;
    case 13: *(volatile s32 *)&constant = 1; break;
    case 14: *(volatile s32 *)0x00100138 = 1; break;
    case 15: return ((s32(*)(void))0x40000000)();
    case 16: return ((s32(*)(void))&variable)();
    case 17: __builtin_trap();
    case 18: for (variable = 0;;) variable++;
    case 19: return deeper(0);
    case 20: ae3_give_up("The file with the levels is missing.");
    case 21: ae3_give_up("");
    case 22: return func_00100060((const s32 *)0x40000000) + 1; /* the game crashes, because of the mod */
    case 23: return func_00100070(0) + 1;
    case 24: return a / variable;
    case 25: return ae3_file_read("words.txt", (void *)0x40000000, 0, 5);
    case 26: return *(volatile s32 *)0x00000010; /* a null pointer: a player's game goes on */
    case 27: __builtin_debugtrap(); break;
    case 28: return ((s32(*)(void))((u32)last_of_all + 1000))();
    }
    return AE3_NEXT(func_00100138)(a, b);
}

s32 last_of_all(s32 a) { return a; }
