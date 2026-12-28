/* The successful net contact supplies the position. The book still has
 * the three earlier catches even if this one is the first in this room. */
#include "way_space_c.h"
void crew_coins(const f32 *where);

static int member(const char *name)
{
    if (same(name, "ape_wod_09") || same(name, "ape_wod_09_a")) return 366;
    if (same(name, "ape_wod_11")) return 368;
    if (same(name, "ape_wod_12")) return 369;
    if (same(name, "ape_spa_09")) return 320;
    return 0;
}

/* All four are in the book, or the one that is just being caught is the last. */
static int complete(int number)
{
    static const int crew[] = {366, 368, 369, 320};
    for (unsigned i = 0; i < COUNT(crew); ++i)
        if (crew[i] != number && !D_00649910[0xcc + crew[i]]) return 0;
    return 1;
}

AE3_WRAP(s32, func_0034BA4C, (u8 *target, s32 requested)) /* CatchTarget_Monkey_onResult */
{
    int number = 0;
    if (enabled(&hall) && playable()) {
        u8 *actor = func_00352868(target);
        if (actor) number = member((const char *)actor + 0x10);
    }
    s32 result = AE3_NEXT(func_0034BA4C)(target, requested);
    /* A parry is the sole result without a catch. On success the game
     * stores the contact at +0x10 before returning, the book follows. */
    if (number && result != 1) {
        const struct Place *place;
        if (!by_number(number, &place) || !is_here(place, func_00207F78()) || !complete(number)) return result;
        if (grant_mark(REWARD_CREW, 100)) {
            crew_coins((const f32 *)(target + 0x10));
            ae3_log("Film crew complete at %d, paid 100", number);
        }
    }
    return result;
}

/* cost: whoever has all four without the coins (an older save, or the last one caught while the hall was switched off)
 * gets them on the next way into the forest or the hall, as soon as the hero can walk. */
static int owed;
void crew_area(const char *area) /* the area is about to be played, see hooks.c */
{
    owed = enabled(&hall) && complete(0) && (same(area, "woods_a") || same(area, "woods_b") || same(area, hall.area));
}
void crew_step(void) /* before StagePlaying_update, see hooks.c */
{
    if (!owed || *func_004D60D0() || (u8)func_0026CC60())
        return;
    if (!all_running(func_0020B288())) return;
    const u8 *hero = func_00221644();
    if (!hero_free(hero_body(hero)))
        return;
    owed = 0;
    if (grant_mark(REWARD_CREW, 100)) {
        crew_coins((const f32 *)(hero + 0x30));
        ae3_log("Film crew complete before, paid 100");
    }
}
