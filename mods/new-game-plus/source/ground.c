#include "counts.h"
#include "block.h"
#include "carry.h"
#include "title_menu.h"
#include "scene.h"

#define PLACE(p, n) extern const struct Place p; _Static_assert(n >= 0 && n < PLACE_LIMIT, "place bit");
#include "places.h"
#undef PLACE
const struct Place *const places[] = {
#define PLACE(p, n) &p,
#include "places.h"
#undef PLACE
    NULL
};

extern s32 func_002384A8(void) __attribute__((weak));                /* playDemo_isRunning */

static u64 selected, seen;
static u64 absent, first_time;   /* could not be built this time; found for the first time by entering it now */
static int ready;
static u32 restored;

void copy_bytes(void *to, const void *from, u32 size)
{
    for (u32 i = 0; i < size; ++i)
        ((u8 *)to)[i] = ((const u8 *)from)[i];
}

void name32(char *target, const char *text)
{
    unsigned i = 0;
    for (; i < 31 && text[i]; ++i)
        target[i] = text[i];
    for (; i < 32; ++i)
        target[i] = 0;
}

static u64 bit(const struct Place *p) { return (u64)1 << p->id; }
static u32 saved_bit(const struct Place *p) { return (u32)bit(p); }  /* zero for scenery */
int our_story(void) { return restored != 0; }
u32 story_number(void) { return restored; }
int menu_available(void) { return ready || !selected; }
int configured(const struct Place *p) { return (selected & bit(p)) != 0; }
int enabled(const struct Place *p) { return our_story() && configured(p); }
int visited(const struct Place *p) { return (seen & bit(p)) != 0; }
void map_ready(int ok) { ready = ok; }
int unbuilt(const struct Place *p) { return (absent & bit(p)) != 0; }

int is_here(const struct Place *p, const char *area)
{
    return enabled(p) && same(area, p->area) && (!p->when || p->when());
}

int story_mode(void)
{
    /* 1/2 are lessons, 3 is time attack and 4 is Free Play. */
    return our_story() && func_00236634() == 0 && !(u8)func_00236928() && (!func_002384A8 || !(u8)func_002384A8());
}
int playable(void) { return ready && story_mode(); }

s32 *place_flags(const struct Place *p) { return p->id < SAVED_PLACES ? marks.flags[p->id] : NULL; }

const struct Place *by_area(const char *area)
{
    EACH_IN(area, p)
        return *p;
    return NULL;
}

int brings_area(const struct Place *p)
{
    EACH_PLACE(q)
        if (configured(*q) && (*q)->world && same((*q)->area, p->area))
            return *q == p;
    return 0;
}

void close_place(const struct Place *p, const char *why)
{
    selected &= ~bit(p);
    ae3_log("The place %d in %s stays closed. %s", p->id, p->area, why);
}

/* The extra lines of this place did not run to their end. Nobody has to look for a monkey that is not there. */
void area_part_failed(const void *owner)
{
    const struct Place *p = owner;
    if (!p || (absent & bit(p)))
        return;
    absent |= bit(p);
    if (first_time & bit(p)) {
        marks.found &= ~saved_bit(p);
        before.found &= ~saved_bit(p);
    }
    if (p->back && (!p->when || p->when()))
        func_002082CC(p->back->area, p->back->start);
    else if (p->escape)
        p->escape();
}

const struct Guest *by_number(int number, const struct Place **place)
{
    EACH_PLACE(p)
        if (configured(*p))
            EACH_APE(m, *p)
                if (m->number == number) {
                    if (place)
                        *place = *p;
                    return m;
                }
    return NULL;
}

int discovered(const struct Place *p)
{
    /* Moving only a card between PCs loses the side file. A catch is proof of a visit. */
    if (marks.found & saved_bit(p))
        return 1;
    EACH_APE(m, p)
        if (D_00649910[0xcc + m->number])
            return 1;
    return 0;
}

int counts(const struct Place *p, int number)
{
    return D_00649910[0xcc + number] || (discovered(p) && !(absent & bit(p)));
}

/* One owner of the live campaign. A preview borrows the game's values,
 * never this state. Only a confirmed load can carry a game-over refusal
 * into the next visit. A fresh story starts with a clean slate. */
static void choose_story(u32 plus, s32 slot)
{
    restored = plus;
    choose_guest_lists();
    seen = absent = first_time = 0;
    if (plus && slot >= 0 && refused_here()) clear_refusals();
    else reset_refusals();
    reset_block();
    if (!plus) return;
    mark_story();
    if (slot >= 0) load_block(slot);
}

AE3_ON(start, (void))
{
    carry_start();
    EACH_PLACE(i) {
        const struct Place *p = *i;
        if (p->available ? !p->available() : p->world != NULL)
            continue;             /* an optional area needs its files */
        if (!p->tick || !ae3_setting(p->tick))
            continue;
        selected |= bit(p);
    }
    choose_story(0, -1);
}

/* worldInfo_load precedes monkeyMap_load. Never admit an area for which
 * area_getMusicName would dereference a missing world entry. */
void check_world(void)
{
    EACH_PLACE(p) {
        if (!configured(*p)) continue;
        _Alignas(16) char key[32];
        name32(key, (*p)->area);
        if (!func_00290F68(key))
            close_place(*p, "The world has no such area.");
    }
}

/* The snake game empties the player's things for a new game of its own and brings them back afterwards. */
extern void *D_0072D4D0;                       /* what the player had before the snake game, or zero */
AE3_WRAP(void, func_002707C8, (void)) /* playStatus_resetGame */
{
    AE3_NEXT(func_002707C8)();
    if (!D_0072D4D0) choose_story(naming_plus() ? new_story_number() : 0, -1);
}

int number_of(const char *saved_value)
{
    _Alignas(16) char key[32];
    name32(key, saved_value);
    extern s32 func_003713F8(void *, const char *); /* Variables_getNumber */
    return func_003713F8(D_0073F810, key);
}

AE3_ON(loaded, (s32 slot))
{
    carry_loaded(slot);
    choose_story(marked_story(), slot);
}

AE3_ON(saved, (s32 slot))
{
    carry_saved(slot);
    if (our_story())
        save_block(slot);
    else
        ae3_keep(slot, NULL, 0);
}

/* A death puts the hero into the same area again: that is no new way. */
static char here[32], came_from[32];
const char *area_before(void) { return came_from; }

AE3_WRAP(void, func_00270B24, (const char *first, s32 mode)) /* playStatus_beginStage */
{
    counts_begin();
    if (ready)
        seen = 0;
    carry_before_stage(mode);
    came_from[0] = here[0] = 0;
    reset_return();
    EACH_PLACE(p)
        if ((*p)->begin) (*p)->begin();
    AE3_NEXT(func_00270B24)(first, mode);
    /* The new mode is set now. A trial must not spend the visit after a defeat. */
    if (story_mode()) stage_after_refusal(first);
    /* The game takes its snapshot after entering the first area. */
    if (ready) {
        before = marks;
        note_ordinary(first);
    }
    carry_after_stage();
}

AE3_WRAP(void, func_00271360, (void)) /* playStatus_restoreStageStart */
{
    counts_begin();
    AE3_NEXT(func_00271360)();
    if (ready) {
        marks = before;
        seen = 0;
    }
}

AE3_WRAP(void, func_00270DA8, (void)) /* playStatus_endStage */
{
    counts_begin();
    int restore = ready && func_00236634() != 0;
    AE3_NEXT(func_00270DA8)();
    if (restore)
        marks = before;
    if (ready)
        seen = 0;
    carry_end_stage();
}

/* A lost gadget normally waits in its room. A one-way door can leave it
 * out of reach until the stage ends. A restart in the same room keeps it. */
static void return_gadgets(const char *next)
{
    static const _Alignas(16) char keys[][3][32] = {
        {"drop_net_area", "drop_net_position", "drop_net_monkey"},
        {"drop_clb_area", "drop_clb_position", "drop_clb_monkey"}
    };
    static const _Alignas(16) char empty[32] = "";
    void *stage = func_00271710();
    for (unsigned i = 0; i < COUNT(keys); ++i) {
        _Alignas(16) char area[32] = "";
        func_003714A0(area, stage, keys[i][0]);
        if (!area[0] || same(area, next)) continue;
        EACH_IN(area, p) {
            if (!(*p)->flags[0]) continue;
            func_003714F4(stage, keys[i][0], empty);
            func_003714F4(stage, keys[i][1], empty);
            func_00371424(stage, keys[i][2], -1);
            break;
        }
    }
}

void machines_begin(void);           /* machines.c */
AE3_WRAP(void, func_002715B0, (const char *area)) /* playStatus_enterArea */
{
    machines_begin();
    first_time = 0;
    if (!same(area, here)) {
        if (playable()) return_gadgets(area);
        copy_bytes(came_from, here, sizeof here);
        name32(here, area);
    }
    if (same(area, "travel_a") || same(area, "travel_b")) {
        counts_begin();
        if (playable())
            clear_refusals(); /* ground-b: only the station ends a refusal during play */
    }
    if (playable())
        EACH_IN(area, p) {
            if (!(marks.found & saved_bit(*p)))
                first_time |= bit(*p);
            seen |= bit(*p);
            absent &= ~bit(*p);
            marks.found |= saved_bit(*p);
        }
    AE3_NEXT(func_002715B0)(area);
}

/* Preserve the original save's dictionary. The hall's script uses three keys
 * of its own which the released campaign would never have written. */
static s32 *private_flag(void *table, const char *name)
{
    if (!ready || table != D_0073F810)
        return NULL;
    EACH_PLACE(p)
        if (enabled(*p))
            for (unsigned i = 0; place_flags(*p) && i < COUNT((*p)->flags) && (*p)->flags[i]; ++i)
                if (same((*p)->flags[i], name) && (!(*p)->when || (*p)->when()))
                    return &place_flags(*p)[i];
    return NULL;
}

AE3_WRAP(s32, func_003713F8, (void *table, const char *key)) /* Variables_getNumber */
{
    if (title_survival(table, key))
        return 1;
    s32 *v = private_flag(table, key);
    return v ? *v : AE3_NEXT(func_003713F8)(table, key);
}
AE3_WRAP(void, func_00371424, (void *table, const char *key, s32 value)) /* Variables_setNumber */
{
    if (carry_skip_write(table))
        return;
    s32 *v = private_flag(table, key);
    if (v)
        *v = value;
    else
        AE3_NEXT(func_00371424)(table, key, value);
}
