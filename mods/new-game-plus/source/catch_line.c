#include "counts.h"

static int guest_named;

AE3_WRAP(void, func_002B2964, (void *display, s32 number)) /* CaughtNames_show */
{
    counts_named(number);
    const struct Place *place;
    guest_named = by_number(number, &place) && playable() && is_here(place, func_00207F78());
    AE3_NEXT(func_002B2964)(display, number);
}

/* StageCatching sets the counter after the name. Restarting it also arms the
 * last-monkey jingle. A mixed catch or a return visit can change the count. */
AE3_WRAP(void, func_0029169C, (s32 unused, s32 left)) /* StatusValues_setMonkeys */
{
    int guest = guest_named;
    guest_named = 0;
    if (!guest || func_0029157C()[1] != left) /* StatusValues.monkeysLeft */
        AE3_NEXT(func_0029169C)(unused, left);
}
