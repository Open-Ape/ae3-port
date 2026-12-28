/* Tells the mods when something has happened in the game: ae3_on_step and the others of ae3_mod.h.
 *
 * This is code of the port, but it goes around functions of the game as a mod in the exact form does. It lies outside of all mods: if one of them goes around
 * func_0051E198 too, it runs between before_picture and after_picture, and if one takes the place of a function, the moment still comes.
 *
 * tools/gamebuild makes moments.o from this folder for each version of the game, beside game.elf. The port loads that file only if a mod has code or needs the
 * guard in best_times.c. No caller of these functions looks at what they leave in the register of the result, so nothing here has to hand that on. */
#include "ae3_mod.h"
#include "mc_access.h"
#include "moments.h"

struct ae3_moment_table ae3_moments;
/* The function that is being called, 0: none. If the game stops there, the port knows by this whose it was: one that ends with a jump to another function is not
 * on the stack any more. */
u32 ae3_moment_now;

/* Calls everything that wants to know of a moment, the lowest mod first. `types` and `values` stand in brackets. One moment can come inside of another. */
#define TELL(moment, types, values)                                              \
    do {                                                                         \
        u32 before = ae3_moment_now;                                             \
        s32 i;                                                                   \
        for (i = 0; i < ae3_moments.count[ae3_moment_##moment]; i++) {           \
            ae3_moment_now = ((u32 *)ae3_moments.calls[ae3_moment_##moment])[i]; \
            ((void(*) types)ae3_moment_now) values;                              \
        }                                                                        \
        ae3_moment_now = before;                                                 \
    } while (0)

extern s32 D_006923DC;           /* number of the saved game that was used last */
const char *func_00207F78(void); /* the name of the area */

/* The game makes its own global objects here, before main(). Those of the mods come first: their functions may already run while it does. */
AE3_WRAP(void, func_00428AB8, (void))
{
    TELL(constructors, (void), ());
    AE3_NEXT(func_00428AB8)();
}

/* main() */
AE3_WRAP(s32, func_001037E8, (s32 argc, char **argv))
{
    TELL(start, (void), ());
    return AE3_NEXT(func_001037E8)(argc, argv);
}

/* Once in each turn of the loop in main() */
AE3_WRAP(void, func_00253904, (void))
{
    TELL(step, (void), ());
    AE3_NEXT(func_00253904)();
}

/* Reads the controllers */
AE3_WRAP(void, func_0026EB34, (void))
{
    AE3_NEXT(func_0026EB34)();
    TELL(input, (void), ());
}

/* Sets up an area that has just been entered */
AE3_WRAP(void, func_0022D7B4, (void))
{
    AE3_NEXT(func_0022D7B4)();
    TELL(area, (const char *), (func_00207F78()));
}

/* Draws a picture */
AE3_WRAP(void, func_0051E198, (void *screen))
{
    TELL(before_picture, (void), ());
    AE3_NEXT(func_0051E198)(screen);
    TELL(after_picture, (void), ());
}

/* Unpacks the saved game that the player has chosen. func_00531F18 looks like the better place, but that one only reads all six for the menu. */
AE3_WRAP(void, func_00237C90, (void *copy))
{
    AE3_NEXT(func_00237C90)(copy);
    TELL(loaded, (s32), (D_006923DC));
}

/* Does the next bit of the work with the memory card, once in each step of the game. The menu sets `error` to 0 when it begins to save. */
AE3_WRAP(void, func_0052FB10, (McAccess *card))
{
    s32 step = card->step;
    AE3_NEXT(func_0052FB10)(card);
    if (step == MC_SAVED && card->step == MC_IDLE && !card->error)
        TELL(saved, (s32), (card->index));
}
