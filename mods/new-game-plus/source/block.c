#include "block.h"

struct Marks marks, before;

enum { version = 2 };
struct Kept {
    struct Marks marks;
    u32 time;
    u8 reserved[77];
    u8 tagged, pad[2];
    u32 story;
    u8 future[52];
};
_Static_assert(sizeof(struct Kept) == 576, "version 2 slot layout");
_Static_assert(__builtin_offsetof(struct Kept, tagged) == 517, "bring_story.py note marker");

_Static_assert(__builtin_offsetof(struct Kept, story) == 520, "story number in v2 padding");

void brought_monkey(void) { marks.brought_monkey = 1; }
int has_brought_monkey(void) { return marks.brought_monkey; }

/* Version 2 also records completed encounters here. A mark never changes the balance. */
int grant_mark(int reward)
{
    if ((unsigned)reward >= 32 || !playable() || (marks.rewards & (1u << reward)))
        return 0;
    marks.rewards |= 1u << reward;
    return 1;
}

int heard(int n)
{
    return (unsigned)n < 32 && (marks.heard & (1u << n)) != 0;
}

void hear(int n)
{
    if ((unsigned)n < 32 && playable()) {
        marks.heard |= 1u << n;
    }
}

void reset_block(void)
{
    marks = (struct Marks){.version = version, .disc = (u8)ae3_disc()};
    before = marks;
}

/* The clock stands still at the desk. Even for the same story an
 * earlier copy of the slot must not inherit later discoveries. */
static int same_story(const struct Kept *old, u32 id)
{
    return old->tagged && old->story == id && old->time <= (u32)number_of("total_play_time");
}

static const _Alignas(16) char marker[32] = "new_game_plus";

void mark_story(void)
{
    func_00371424(D_0073F810, marker, (s32)story_number());
}

u32 marked_story(void)
{
    return (u8)func_00236928() ? 0 : number_of(marker);
}

void load_block(s32 slot)
{
    struct Kept in = {0};
    int size = ae3_kept(slot, &in, sizeof in);
    if (size > 0) {
        if (in.marks.version == 1)
            ae3_log("Ignoring version 1 marks beside slot %d.", slot + 1);
        else if (size == sizeof in && in.marks.version == version && in.marks.disc == marks.disc && same_story(&in,story_number()))
            marks = in.marks;
        else
            ae3_log("Extra progress for slot %d does not match this save. Loading the story without it.", slot + 1);
    }
    before = marks;
}

void save_block(s32 slot)
{
    /* The game has already replaced the slot. Its note must follow it. */
    struct Kept out = {.marks = marks, .tagged = 1, .story = story_number()};
    out.time = number_of("total_play_time");
    ae3_keep(slot, &out, sizeof out);
}
