/* Radar doors are reported by live ChangeArea objects. A changed destination
 * must not hide the ordinary stage beyond it. */
#include "way_space_c.h"

static const _Alignas(16) char great_door[32] = "warp_BtoC";
static const char *asking;

/* Only the radar's synchronous comparison gets an extra signal. Leave the
 * book, gate, stage goal, monkey map and all real caught counts alone. */
static int missed(const char *area)
{
    if (!playable() || !(u8)func_00236908() || !D_00649910[0xcc + 362])
        return 0;
    const char *here = func_00207F78();
    const struct Place *place = NULL;
    if (same(area, hall_door.instead) && door_here(&hall_door, here)) {
        /* The second, unused G door can populate the game's area cache
         * first. Look for the actual replacement in either order. */
        const u8 *door = func_0020B150(great_door);
        if (door && same((const char *)door + 0x110, hall.area))
            place = &hall;
    } else {
        EACH_DOOR(d) {
            if (same((*d)->place->area, area) && door_here(*d, here)) {
                place = (*d)->place;
                break;
            }
        }
    }
    return place && !unbuilt(place) && !refused(place) && !discovered(place) &&
           !(u8)func_002374E8(place->stage);
}

AE3_WRAP(s32, func_0025C794, (const char *area)) /* area_countMonkeys */
{
    s32 count = AE3_NEXT(func_0025C794)(area);
    return count + (asking && same(asking, area) && missed(area));
}

AE3_WRAP(void, func_00234FEC, (s32 kind, const char *name, const void *matrix)) /* transmitters_add */
{
    if (kind != 3) {
        AE3_NEXT(func_00234FEC)(kind, name, matrix);
        return;
    }
    const char *here = func_00207F78();
    const char *beyond = NULL;
    if (playable()) {
        if (same(name, hall.area) && enabled(&hall) && !same(here, hall.area) && !same(here, hall_door.area))
            return; /* no stale marks outside the ring */
        EACH_DOOR(i) {
            const struct Door *d = *i;
            if (!*d->instead || !same(name, d->place->area) || !door_here(d, here)) continue;
            if (d->keep_signal) beyond = d->instead;
            else name = d->instead;
            break;
        }
    }
    const char *previous = asking;
    asking = name;
    AE3_NEXT(func_00234FEC)(kind, name, matrix);
    asking = previous;
    if (beyond) AE3_NEXT(func_00234FEC)(kind, beyond, matrix);
}
