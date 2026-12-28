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

/* lists.c admits guest numbers only when otherwise unused or in JP's
 * debug stage. The reader puts the new entries in kind s8 (10). */
AE3_WRAP(void, func_0050E070, (struct List *list, struct Row *rows, s32 n)) /* MonkeyMapEntries_construct */
{
    int changed = 0;
    for (s32 i = 0; i < n; ++i)
        if (by_number(rows[i].number,NULL)) changed = 1;
    if (!changed || count >= COUNT(changes) || (unsigned)n > COUNT(extra) - used) {
        AE3_NEXT(func_0050E070)(list,rows,n);
        return;
    }
    struct Pair *pair = &changes[count++];
    pair->live = list;
    pair->plus.rows = extra + used;
    s32 original = 0;
    for (s32 i = 0; i < n; ++i) {
        const int guest = by_number(rows[i].number,NULL) != NULL;
        if (!guest || rows[i].kind == 10) extra[used++] = rows[i];
        if (!guest || rows[i].kind != 10) rows[original++] = rows[i];
    }
    pair->plus.count = (extra + used) - pair->plus.rows;
    AE3_NEXT(func_0050E070)(list,rows,original);
    pair->ordinary = *list;
    if (our_story()) *list = pair->plus;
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
