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

/* A defeat lasts through restoreStageStart and the ensuing beginStage, until the hero stands in the station. A game over needs more: the
 * title follows it, then "play on" or a save, and both begin in the station. So the old way then stands for one whole further visit. */
static u64 declined, over, spared;               /* over: a game over in there. spared: the visit after it has begun */
static u64 mark(const struct Place *p) { return (u64)1 << p->id; }
static u32 owner;
int refused_here(void) { return over && owner == story_number(); }
void reset_refusals(void) { declined = over = spared = 0; owner = 0; }
void clear_refusals(void)
{
    declined = 0;
    over &= ~spared;
    spared = 0;
}
/* Ask before the game's own StageDeath_chooseField, which fills the energy again: see hooks.c. */
void refuse(const struct Place *p)
{
    if (!enabled(p))
        return;
    declined |= mark(p);
    if ((u8)func_004D6EEC()) {
        owner = story_number();
        over |= mark(p);
    }
}
int refused(const struct Place *p) { return ((declined | over) & mark(p)) != 0; }
void stage_after_refusal(const char *first)
{
    if (same(first, "zero_a"))                   /* a new story */
        reset_refusals();
    EACH_PLACE(p) {
        const char *stage = (*p)->stage;
        int n = 0;
        while (stage[n] && stage[n] == first[n])
            ++n;
        if (!stage[n] && first[n] == '_')
            spared |= over & mark(*p);
    }
}

/* prepare() can ask for its own points. They must be in the list by then, even
 * on the way back when the old door is wanted but its return point is needed. */
int door_here(const struct Door *d, const char *area)
{
    return enabled(d->place) && same(area, d->area) && (!d->when || d->when());
}

int prepare_door(const struct Door *d)
{
    return (d->allow_refused || !refused(d->place)) && (!d->prepare || d->prepare());
}

void door_lines(const char *area, struct AreaLines *lines)
{
    EACH_DOOR(i) {
        const struct Door *d = *i;
        if (door_here(d, area) && prepare_door(d))
            /* Losing a door in the old room must not run the destination's escape. */
            *area_part(lines) = (struct AreaPart){.filter = d->filter, .after = d->after, .id = d->place->id};
    }
}
