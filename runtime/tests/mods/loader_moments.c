/* In place of game/mods/moments.c, for the tiny game: it has none of the functions that moments.c goes around. func_00100130(100 + n) tells the moment with the
 * number n, with the slot 3. The names are those of the exact form, as tools/gamebuild gives them. */
#include "ae3_mod.h"
#include "../../../game/mods/moments.h"

struct ae3_moment_table ae3_moments;
u32 ae3_moment_now;
s32 ae3_guards_best_times;
extern s32 (*ae3_next_func_00100138)(s32, s32);

s32 f_00100138(s32 a, s32 b)
{
    const s32 moment = a - 100;
    const u32 before = ae3_moment_now;
    s32 i;
    if (moment < 0 || moment >= ae3_moments_in_all)
        return ae3_next_func_00100138(a, b);
    for (i = 0; i < ae3_moments.count[moment]; i++) {
        ae3_moment_now = ((u32 *)ae3_moments.calls[moment])[i];
        if (moment == ae3_moment_area)
            ((void (*)(const char *))ae3_moment_now)("seaside_a");
        else
            ((void (*)(s32))ae3_moment_now)(b);
    }
    ae3_moment_now = before;
    return ae3_moments.count[moment];
}
