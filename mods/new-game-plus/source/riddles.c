#include "block.h"

int solved(const struct Place *p, int n)
{
    return (unsigned)p->id < SAVED_PLACES && (unsigned)n < 8 && (marks.solved[p->id] & (1u << n)) != 0;
}

void solve(const struct Place *p, int n)
{
    if ((unsigned)p->id < SAVED_PLACES && (unsigned)n < 8 && enabled(p) && playable())
        marks.solved[p->id] |= 1u << n;
}

/* Called with setupArea and its argument still on the Lua stack. A bit
 * without a name is for the place alone and has no effect on the script. */
int at_start(const struct Place *p)
{
    for (unsigned i = 0; i < COUNT(p->riddles); ++i)
        if (p->riddles[i] && solved(p, i) && !area_flag(p->riddles[i]))
            return 0;
    return 1;
}

int place_open(const struct Place *p)
{
    if (!enabled(p) || !playable() || unbuilt(p)) return 0;
    return p->open_riddle && p->open_riddle();
}
