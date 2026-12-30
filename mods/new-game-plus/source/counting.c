#include "village.h"
#include "harbor.h"
#include "counts.h"
#include "carry.h"

struct Entry { char area[32]; int number, color, kind; };

/* The password routine knows only the digit. One step earlier we also have
 * the number and area, so each s8 can be hidden independently. The game
 * continues to handle all eight passwords and all skips for completion. */
static int hidden; /* above zero: the game sees only its own monkeys */

AE3_WRAP(s32, func_0050D7B8, (const struct Entry *row, s32 filter, s32 skip)) /* MonkeyMapEntry_isPresent */
{
    if (row->kind == 10) {
        const struct Place *p;
        if (by_number(row->number, &p) && same(row->area, p->area))
            return !(u8)skip && !hidden && (guest_run() || (story_mode() && playable())) &&
                   counts(p, row->number);
    }
    return AE3_NEXT(func_0050D7B8)(row, filter, skip);
}

/* presentStage_countMonkeysToCatch delegates here outside time attack. Exclude
 * the guests before the subtraction is clamped, only for the current story goal. */
AE3_WRAP(s32, func_00236414, (const char *stage)) /* stage_countMonkeysToCatch */
{
    EACH_PLACE(p)
        if (enabled(*p) && same(stage, (*p)->stage) && (u8)func_002374E8(stage)) {
            ++hidden;
            int n = AE3_NEXT(func_00236414)(stage);
            --hidden;
            return n;
        }
    return AE3_NEXT(func_00236414)(stage);
}

/* Ordinary catches keep their usual goal even when there are extra monkeys. */
struct Area { u8 other[0x68]; const char *stage; };
static int ordinary_left, guest_stage;
void note_ordinary(const char *first)
{
    _Alignas(16) char key[32];
    name32(key, first);
    const struct Area *area = func_00290F68(key);
    guest_stage = 0;
    if (area && area->stage)
        EACH_PLACE(p)
            if ((*p)->guests && enabled(*p) && same(area->stage, (*p)->stage)) guest_stage = 1;
    ++hidden;
    ordinary_left = area && area->stage ? func_00236414(area->stage) : 0;
    --hidden;
}
AE3_WRAP(s32, func_00236B44, (void)) /* presentStage_isCleared, asked after each catch */
{
    int cleared = (u8)AE3_NEXT(func_00236B44)();
    if (!cleared && playable() && story_mode() && ordinary_left > 0) {
        ++hidden;
        cleared = (u8)AE3_NEXT(func_00236B44)();
        --hidden;
    }
    return counts_cleared(cleared);
}

/* The constructor guesses one catch. Strike finally knows its target, and
 * the wide net asks again with the whole list. Use the same two possible
 * finishes as presentStage_isCleared, before any caught flags change. */
extern s32 func_00236508(void);    /* presentStage_countMonkeysToCatch */
extern s32 func_002369F4(void);    /* presentStage_isTomoOrSpaceInStory */
struct Targets { u8 pad[4]; void **items; s32 count; u8 gap[12]; s32 type, index; };

static const struct Targets *catch_targets(u8 *action, int all)
{
    u8 *owner = action ? *(u8 **)(action + 0x20) : NULL;
    const struct Targets *list = owner ? *(struct Targets **)(owner + 0x40c) : NULL;
    if (!list || !list->items || list->count <= 0) return NULL;
    if (!all && (unsigned)list->index >= (unsigned)list->count) return NULL;
    return list;
}

static const struct Place *guest_target(void *item)
{
    u8 *actor = func_00352868(item);
    if (!actor) return NULL;
    const char *name = (const char *)actor + 0x10;
    const char *area = func_00207F78();
    EACH_IN(area, p)
        EACH_APE(m, *p)
            if (same(name, m->name) || (m->alternate && same(name, m->alternate))) return *p;
    return NULL;
}

static void rank_net(u8 *action, int all)
{
    if (!guest_stage || !playable() || !story_mode() || (u8)func_002369F4()) return;
    const struct Targets *list = catch_targets(action, all);
    if (!list) return;
    int first = all ? 0 : list->index;
    int count = all ? list->count : 1;
    int ordinary = count, passage = 0;
    for (int i = first; i < first + count; ++i) {
        if (!list->items[i]) return; /* Keep the game's rank for an incomplete catch. */
        const struct Place *p = guest_target(list->items[i]);
        if (p) {
            --ordinary;
            if (passage_guest(p)) passage = 1;
        }
    }
    int left;
    if (ordinary_left > 0) {
        ++hidden;
        left = func_00236508() - ordinary;
        --hidden;
    } else {
        /* Only a guest outside a passage can finish a return visit. */
        left = func_00236508() - count;
    }
    if (passage && !ordinary && left <= 0) left = 1;
    *(s32 *)(action + 0x180) = left > 0 ? left == 1 : 2;
}

AE3_WRAP(s32, func_0034D3DC, (u8 *action)) /* CatchAction_stepBeginStrike */
{
    rank_net(action, 0); /* strike copies the rank and may still choose a parry */
    return AE3_NEXT(func_0034D3DC)(action);
}

/* The original low angles can put the deck rails or hut posts
 * between the net and the camera. The theater seats can also hide a
 * catch. Keep the original actor's shot and all random draws intact. */
extern const struct Place audience;
AE3_WRAP(s32, func_0034E318, (u8 *action)) /* CatchAction_stepBeginSuccess */
{
    int aisle = 0;
    if (in_play(&audience)) {
        const struct Targets *list = catch_targets(action, 0);
        if (list && list->items[list->index])
            aisle = guest_target(list->items[list->index]) == &audience;
    }
    s32 result = AE3_NEXT(func_0034E318)(action);
    if (in_play(&palace) || in_play(&harbour)) {
        f32 *lift = (f32 *)(action + 0x64);
        if (*lift < 23) *lift = 23;
    } else if (aisle) {
        /* Tightest, highest orbit from CatchAction_prepareSuccess. */
        *(f32 *)(action + 0x60) = 40;
        *(f32 *)(action + 0x64) = 30;
    }
    return result;
}

AE3_WRAP(void, func_0034CF08, (u8 *action, u8 record)) /* CatchAction_updateRank */
{
    AE3_NEXT(func_0034CF08)(action, record);
    if (record) rank_net(action, 1);
}

/* These choose by the game's own monkeys alone. A film with a guest could not be played without this mod, and a
 * finished stage stays finished at the gate: its mark, its trophy and Free Play. */
#define WITHOUT_GUESTS(name, parameters, call)      \
    AE3_WRAP(void, name, parameters)                \
    {                                               \
        ++hidden;                                   \
        call;                                       \
        --hidden;                                   \
    }
WITHOUT_GUESTS(func_00146E14, (void), AE3_NEXT(func_00146E14)()) /* audition_findStagesWithMonkeys */
AE3_WRAP(s32, func_00146F7C, (s32 index)) /* audition_countCaughtMonkeys */
{
    ++hidden;
    s32 n = AE3_NEXT(func_00146F7C)(index);
    --hidden;
    return n;
}
WITHOUT_GUESTS(func_0014704C, (void), AE3_NEXT(func_0014704C)()) /* audition_chooseMonkey */
/* StageStart still sees the station's mode. Show the original tally
 * on the way into a race or Free Play, just as the gate does. */
AE3_WRAP(void, func_004E5E54, (struct StageStart *scene)) /* StageStartScene_begin */
{
    int hide = scene->mode != 0;
    hidden += hide;
    carry_stage_start(scene, AE3_NEXT(func_004E5E54));
    hidden -= hide;
}

/* carry: keep hidden set through the original draw and carry's own completion checks. */
WITHOUT_GUESTS(func_002B8D34, (void), carry_choose(AE3_NEXT(func_002B8D34)))
WITHOUT_GUESTS(func_0053D950, (void *row, f32 opacity), carry_row(row, opacity, AE3_NEXT(func_0053D950)))
WITHOUT_GUESTS(func_0053D5E4, (void *mark), carry_clear_mark(mark, AE3_NEXT(func_0053D5E4)))
AE3_WRAP(s32, func_00236570, (void)) /* gameProgress_hasEmptyStage, for a comment of the guide */
{
    ++hidden;
    s32 empty = AE3_NEXT(func_00236570)();
    --hidden;
    return empty;
}
WITHOUT_GUESTS(func_0053DF24, (void *row), AE3_NEXT(func_0053DF24)(row)) /* MonkeyCount_draw */

/* Only the book borrows portraits. CinemaTitle uses the original packs
 * 368 and 369 as two fixed actors, even with no forest catches. */
static int book;
AE3_WRAP(void, func_00534188, (void *list)) /* MonkeyList_update */
{
    ++book;
    AE3_NEXT(func_00534188)(list);
    --book;
}

AE3_WRAP(s32, func_0025D6A4, (void *packs, s32 number)) /* MonkeyPacks_request */
{
    const struct Place *p;
    /* The catch table has seven more slots than either portrait pack.
     * Those numbers can never name a native archive entry. */
    int extra = number >= 563 && number < 570;
    const struct Guest *m = book || extra ? by_number(number, &p) : NULL;
    if (m && m->portrait > 0 && m->portrait < 563 && (extra || (discovered(p) && playable()))) {
#ifdef NGP_TEST_BUILD
        ae3_log("Counts portrait %d from %d",number,m->portrait);
#endif
        number = m->portrait;
    }
    return AE3_NEXT(func_0025D6A4)(packs, number);
}

/* Fortune walks the birthday index directly. Skip a guest here, while the
 * cursor can still find the next birthday, before a name or model is chosen. */
struct Birthday { u8 data[0x40]; s32 number; };
AE3_WRAP(struct Birthday *, func_0025C2FC, (void *db, s32 month, s32 day, s32 *cursor))
{
    struct Birthday *row;
    do {
        row = AE3_NEXT(func_0025C2FC)(db,month,day,cursor);
    } while (row && our_story() && by_number(row->number,NULL));
    return row;
}
