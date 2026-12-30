#include "ground.h"

/* The game builds one array per stage, then shares it between the radar,
 * the book and its counters. Preserve the original allocation and rows.
 * Only a committed Plus story borrows the version with the extra entries.
 * Switching changes two fields per affected stage, never an actor or save. */
struct Row { char area[32]; s32 number, color, kind, padding; };
struct List { struct Row *rows; s32 count; };
struct Pair { struct List *live, ordinary, plus; };
static struct Pair changes[PLACE_LIMIT];
static _Alignas(16) struct Row extra[570]; /* the game's capture flags */
static unsigned count, used;

void choose_guest_lists(void)
{
    for (unsigned i = 0; i < count; ++i) {
        struct Pair *pair = &changes[i];
        *pair->live = our_story() ? pair->plus : pair->ordinary;
    }
}

static struct GuestMap *reading_map;

void begin_guest_map(struct GuestMap *map)
{
    map->previous_count = count;
    map->previous_used = used;
    map->failed = 0;
    reading_map = map;
}

/* A partially read map must never become selectable when loading a save. */
int finish_guest_map(int parsed)
{
    struct GuestMap *map = reading_map;
    reading_map = NULL;
    if (!parsed || map->pending || map->failed) {
        count = map->previous_count;
        used = map->previous_used;
        return 0;
    }
    choose_guest_lists();
    return 1;
}

/* Same color and radar class decoders as MonkeyMapReader::startElement. */
extern s32 func_0050E110(void *, const char *);
extern s32 func_0050E1F8(void *, const char *);

AE3_WRAP(void, func_0050E070, (struct List *list, struct Row *rows, s32 n)) /* MonkeyMapEntries_construct */
{
    AE3_NEXT(func_0050E070)(list, rows, n);
    struct GuestMap *map = reading_map;
    if (!map || map->failed) return;
    u64 insert = 0;
    unsigned needed = n;
    EACH_PLACE(p) {
        u64 bit = (u64)1 << (*p)->id;
        if ((map->pending & bit) && same(map->stage, (*p)->stage)) {
            if (map->after[(*p)->id] > (unsigned)n) return;
            insert |= bit;
            EACH_APE(m, *p) ++needed;
        }
    }
    /* On JP the forest numbers still belong to the test stage in the
     * original map. Omit them only from that stage's Plus copy. */
    int test = same(map->stage, "test");
    unsigned omitted = 0;
    if (test)
        for (s32 i = 0; i < n; ++i)
            if (by_number(rows[i].number, NULL)) ++omitted;
    if (!insert && !omitted) return;
    if (count >= COUNT(changes) || needed - omitted > COUNT(extra) - used) {
        map->failed = 1;
        return;
    }
    struct Row *start = extra + used;
    for (s32 i = 0; i <= n; ++i) {
        EACH_PLACE(p) {
            if (!(insert & ((u64)1 << (*p)->id)) || map->after[(*p)->id] != (unsigned)i) continue;
            EACH_APE(m, *p) {
                struct Row *row = &extra[used++];
                name32(row->area, (*p)->area);
                row->number = m->number;
                row->color = func_0050E110(NULL, m->color);
                row->kind = func_0050E1F8(NULL, "s8");
                row->padding = 0;
            }
        }
        if (i < n && !(test && by_number(rows[i].number, NULL))) extra[used++] = rows[i];
    }
    map->pending &= ~insert;
    struct Pair *pair = &changes[count++];
    pair->live = list;
    pair->ordinary = *list;
    pair->plus.rows = start;
    pair->plus.count = extra + used - start;
}

/* Only the game owns storage that its destructor may free. */
AE3_WRAP(void, func_0050E00C, (void *self, void *key, struct List *list)) /* MonkeyMapDestroyer_call */
{
    for (unsigned i = 0; i < count; ++i)
        if (changes[i].live == list) {
            *list = changes[i].ordinary;
            changes[i] = changes[--count];
            if (!count) used = 0;
            break;
        }
    AE3_NEXT(func_0050E00C)(self,key,list);
}
