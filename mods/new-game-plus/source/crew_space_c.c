#include "way_space_c.h"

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
    /* A parry is the sole result without a catch. The book updates after this call. */
    if (number && result != 1) {
        const struct Place *place;
        if (by_number(number, &place) && is_here(place, func_00207F78()) && complete(number))
            grant_mark(REWARD_CREW);
    }
    return result;
}

/* The last catch may have happened before the hall was enabled. */
void crew_area(const char *area)
{
    if (enabled(&hall) && complete(0) && (same(area, "woods_a") || same(area, "woods_b") || same(area, hall.area)))
        grant_mark(REWARD_CREW);
}
