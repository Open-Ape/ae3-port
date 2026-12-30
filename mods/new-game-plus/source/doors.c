#include "ground.h"

#define DOOR(name) extern const struct Door name;
#include "doors.h"
#undef DOOR
const struct Door *const doors[] = {
#define DOOR(name) &name,
#include "doors.h"
#undef DOOR
    NULL
};

/* prepare() can ask for its own points. They must be in the list by then, even
 * on the way back when the old door is wanted but its return point is needed. */
int door_here(const struct Door *d, const char *area)
{
    return enabled(d->place) && same(area, d->area) && (!d->when || d->when());
}

int prepare_door(const struct Door *d)
{
    return !unbuilt(d->place) && (!d->prepare || d->prepare());
}

void door_lines(const char *area, struct AreaLines *lines)
{
    EACH_DOOR(i) {
        const struct Door *d = *i;
        if (!same(area, d->area) || !our_story()) continue;
        /* Unreachable guests must not be required for a clear in Free Play. */
        const struct Place *destination = !d->decoration && d->place->guests && guest_run() ? d->place : NULL;
        const char *why = NULL;
        if (!configured(d->place))
            why = !ae3_setting(d->place->tick) ? "option off" : "room files unavailable or world entry missing";
        else if (d->when && !d->when())
            why = "different stage route";
        else if (!prepare_door(d)) {
            why = unbuilt(d->place) ? "room setup failed this visit" : "entrance check failed";
            if (destination) area_part_failed(destination);
        }
        if (why) {
            if (!d->decoration)
                ae3_log("Door %s to %s closed: %s.", area, d->place->area, why);
            continue;
        }
        if (destination) entrance_ready(destination);
        *area_part(lines) = (struct AreaPart){.filter = d->filter, .after = d->after, .id = d->place->id, .owner = destination};
    }
}
