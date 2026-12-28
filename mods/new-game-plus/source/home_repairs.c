#include "world.h"

extern const char *D_006BC868[2]; /* boss_StartDemo::doUpdate indexes by hero. */

/* Lend the second pointer for this update only. */
AE3_WRAP(void, func_0045F73C, (void *event))
{
    const char *orig = D_006BC868[1];
    if (orig && same(orig, "D_S010_SATORU") && *(s32 *)D_00649910 == 1 &&
        same(func_00207F78(), "specter1_a") && world_enabled()) {
        D_006BC868[1] = "D_S010_SAYAKA";
        AE3_NEXT(func_0045F73C)(event);
        D_006BC868[1] = orig;
    } else {
        AE3_NEXT(func_0045F73C)(event);
    }
}
