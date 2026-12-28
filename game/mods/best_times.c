/* The best times of the time trials lie in the normal saves, and with a mod that changes the course of the game a time says nothing. So the port sets
 * this variable to 1 if such a mod uses the normal saves (runtime/mods/code.h). The page behind a stage still shows the time, and says so if it is a
 * record, but the save keeps the old one.
 *
 * func_0023586C is the only function that stores a best time, as "trial_" and the name of the stage among the named values of the save. The page
 * behind a stage calls it (func_004EE0A0), and nobody else: for the first time of a stage, and for a better one. That is the same in all three
 * versions. `stage` is the address of its name. */
#include "ae3_mod.h"

s32 ae3_guards_best_times;

AE3_WRAP(void, func_0023586C, (s32 stage, s32 time))
{
    if (!ae3_guards_best_times)
        AE3_NEXT(func_0023586C)(stage, time);
}
