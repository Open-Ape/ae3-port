/* Every chip that the player picks up counts for several: an example for mods with program code. "python modkit build" makes code\chips.o of it. */
#include "ae3_mod.h"

static s32 picked_up; /* since the start of the game. A mod can have variables of its own */

/* The game calls this function when the player has picked up chips: one, five or ten of them. AE3_WRAP goes around it. Now every such call comes here,
   and AE3_NEXT does what the game did before, with another number. */
AE3_WRAP(void, func_0033FCE4, (void *player, s32 chips))
{
    picked_up += chips;
    AE3_NEXT(func_0033FCE4)(player, chips * ae3_setting("times"));
}

/* This runs each time when an area of the game has been set up. The line goes into the log, with the name of the mod in front of it. */
AE3_ON(area, (const char *name))
{
    ae3_log("%s begins. So far %d chips were picked up, and each counts for %d", name, picked_up, ae3_setting("times"));
}
