#include "world.h"

/* The released Music carousel already holds 20 numbered backgrounds
 * (cinema_xmb_028..047) and silence. cinema_sound_007..021 belong to
 * the separate effects editor. Never touch its 15-entry page, or the
 * permanent conte_* flags that also grant sets and ready-made films. */
static int music_rows;

static int earned(void)
{
    if (!world_enabled()) return 0;
    /* stage_progress is the NEXT stage to finish. Unknown progress,
     * including the first visit to Plane, grants no additional rows. */
    static const struct { const char *stage; int count; } after[] = {
        {"hong",1}, {"boss5",2}, {"bay",2}, {"tomo",3},
        {"boss6",4}, {"space",4}, {"specter1",5}, {"specter2",5}, {"round2",5}
    };
    for (unsigned i = 0; i < COUNT(after); ++i)
        if ((u8)func_002374E8(after[i].stage))
            return after[i].count;
    return 0;
}

/* Preserve choices the player already earned in the original game.
 * Only the two music callers below can see an additional unlock. */
AE3_WRAP(s32, func_0012FF24, (void *list, s32 i)) /* FilmList_isSetUnlocked */
{
    s32 known = AE3_NEXT(func_0012FF24)(list, i);
    if (!(u8)known && i >= 15 && i < 15 + music_rows)
        return 1;
    return known;
}

static int available;
AE3_WRAP(void, func_0015721C, (void *menu)) /* CinemaMenu_initMusic */
{
    /* Progress cannot change during editing. Recompute at every menu
     * construction, including a different slot in the same session. */
    available = earned();
    music_rows = available;
    AE3_NEXT(func_0015721C)(menu);
    music_rows = 0;
    if (available) ae3_log("Home: %d additional music choices earned", available);
}

AE3_WRAP(void, func_001578E0, (void *menu)) /* CinemaMenu_updateMusic */
{
    music_rows = available;
    AE3_NEXT(func_001578E0)(menu);
    music_rows = 0;
}
