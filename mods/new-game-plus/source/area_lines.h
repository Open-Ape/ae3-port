#ifndef AREA_LINES_H
#define AREA_LINES_H

#include "ae3_mod.h"

/* The mod supplies area_lines_for and area_part_failed. The game owns the Lua state and discards it after setup.
 * An area can have several owners. Each one is a part, in the order of places.h, with calls of its own: a mistake
 * goes into the log and costs only this part, never the game or the others.
 * filter returns a function of (kind, settings). Return false to omit a call, or edit the settings and return true.
 * A call is made only if no filter omits it. Each filter sees it as the last one left it.
 * after runs once, with the original new_ent, after the area script. Use fixed, bounded Lua 5.0 code. */
enum { AREA_PARTS = 64 };
struct AreaPart {
    const char *filter;
    const char *after;
    int id;                  /* for the log: the number of the place */
    const void *owner;       /* passed to area_part_failed, zero for a part that nobody has to hear of */
};
struct AreaLines {
    unsigned count;
    struct AreaPart part[AREA_PARTS];
};
/* The next free part. One without lines does nothing. */
static inline struct AreaPart *area_part(struct AreaLines *lines)
{
    /* ground-b: a part edited field by field must not inherit a previous area's owner. */
    static struct AreaPart skipped;
    struct AreaPart *part = &skipped;
    if (lines->count < AREA_PARTS)
        part = &lines->part[lines->count++];
    else
        ae3_log("Too many extra parts in one area. Skipping the next part.");
    *part = (struct AreaPart){.id = -1}; /* scenery without a place number */
    return part;
}
int area_flag(const char *name); /* ground-b: protected area_set_flag before setupArea */
void area_lines_for(const char *area, struct AreaLines *lines);
void area_part_failed(const void *owner);
int area_makes_twice(const char *name); /* asked for each monkey that a script makes */

static inline int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
#endif
