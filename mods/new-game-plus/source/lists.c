#include "ground.h"

/* The three documents have a small fixed vocabulary. Copy the player's bytes,
 * editing only complete tags. Nothing here depends on the order of the stages. */
enum { capacity = 160 * 1024 };
static char *scratch;
struct Buffer { char *at, *end; int full; };

static void span(struct Buffer *b, const char *first, const char *last)
{
    if (last - first > b->end - b->at) {
        b->full = 1;
        return;
    }
    while (first < last)
        *b->at++ = *first++;
}
static void put(struct Buffer *b, const char *s)
{
    const char *end = s;
    while (*end) ++end;
    span(b, s, end);
}
static void number(struct Buffer *b, unsigned n)
{
    char digits[12];
    char *p = digits + sizeof digits;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    span(b, p, digits + sizeof digits);
}
static int starts(const char *s, const char *end, const char *prefix)
{
    while (*prefix)
        if (s == end || *s++ != *prefix++)
            return 0;
    return 1;
}
static const char *find(const char *s, const char *end, const char *word)
{
    while (s < end && !starts(s, end, word)) ++s;
    return s;
}
static int matches(const char *at, const char *end, const char *name)
{
    while (*name)
        if (at == end || *at++ != *name++)
            return 0;
    return at < end && *at == '"';
}
static int id_of(const char *tag, const char *end)
{
    unsigned id = 0;
    while (tag < end && *tag >= '0' && *tag <= '9' && id < 1000)
        id = id * 10 + *tag++ - '0';
    return tag < end && *tag == '"' ? (int)id : -1;
}
static int has_area(const char *s, const char *end, const char *key, int offset, const char *area)
{
    while ((s = find(s, end, key)) != end) {
        s += offset;
        if (matches(s, end, area))
            return 1;
    }
    return 0;
}

/* Leave the parser's input and allocations alone. Remember where each
 * area ends, including empty areas that have no row in the native array. */
static int plan_map(struct GuestMap *plan, const char *s, const char *end)
{
    check_world();
    const char *area = NULL, *stage = NULL;
    unsigned rows = 0;
    EACH_PLACE(p) plan->after[(*p)->id] = ~0u;
    /* What does not fit closes one place and not all of them. */
    for (const char *t = s, *in = end; (t = find(t, end, "<")) < end; ++t) {
        const struct Place *p;
        if (starts(t, end, "<s n=\""))
            in = t + 6;
        /* JP put the three forest rows in its test stage. They move below. */
        if (starts(t, end, "<m i=\"") && by_number(id_of(t + 6, end), &p) && !matches(in, end, "test"))
            close_place(p, "Another monkey has one of its numbers.");
    }
    EACH_PLACE(p)
        if (configured(*p) && (*p)->guests && !(*p)->world && !has_area(s, end, "<a n=\"", 6, (*p)->area))
            close_place(*p, "The monkey map has no such area.");
    EACH_PLACE(p)
        if (configured(*p) && (*p)->guests)
            plan->pending |= (u64)1 << (*p)->id;
    for (const char *t = s; (t = find(t, end, "<")) < end; ++t) {
        if (starts(t, end, "<s n=\""))
            stage = t + 6;
        if (starts(t, end, "<m i=\"")) ++rows;
        if (starts(t, end, "<a n=\""))
            area = t + 6;
        /* Keep JP's test stage in its original form. guest_lists.c moves
         * its forest numbers out only in the restored copy of the table. */
        if (starts(t, end, "</a>") && area && stage) {
            EACH_PLACE(p) {
                if (!configured(*p) || !matches(stage, end, (*p)->stage) || !matches(area, end, (*p)->area))
                    continue;
                plan->after[(*p)->id] = rows;
            }
            area = NULL;
        }
        if (starts(t, end, "</s>") && stage) {
            EACH_PLACE(p) {
                if (!configured(*p) || !(*p)->world || !matches(stage, end, (*p)->stage) ||
                    has_area(s, end, "<a n=\"", 6, (*p)->area) || !brings_area(*p))
                    continue;
                EACH_PLACE(q)
                    if (configured(*q) && same((*p)->area, (*q)->area))
                        plan->after[(*q)->id] = rows;
            }
            /* The native stage end callback skips empty vectors. */
            if (!rows) {
                EACH_PLACE(p) {
                    u64 bit = (u64)1 << (*p)->id;
                    if ((plan->pending & bit) && matches(stage, end, (*p)->stage)) {
                        close_place(*p, "The stage has no monkey list.");
                        plan->pending &= ~bit;
                    }
                }
            }
            stage = NULL;
            rows = 0;
        }
    }
    EACH_PLACE(p)
        if ((plan->pending & ((u64)1 << (*p)->id)) && plan->after[(*p)->id] == ~0u)
            return 0;
    return 1;
}

static int world(struct Buffer *b, const char *s, const char *end)
{
    unsigned extra = 0;
    EACH_PLACE(p)
        if (configured(*p) && brings_area(*p) && !has_area(s, end, " name=\"", 7, (*p)->area))
            ++extra;
    if (!extra) return 0;
    const char *count = find(s, end, " area_num=\"");
    if (count == end) return 0;
    count += 11;
    int old = id_of(count, end);
    if (old < 1) return 0;
    span(b, s, count);
    number(b, old + extra);
    const char *copy = find(count, end, "\"");
    for (const char *t = copy; (t = find(t, end, "<stage ")) < end; ++t) {
        const char *tag = find(t, end, ">"), *last = find(tag, end, "</stage>");
        if (last == end) return 0;
        EACH_PLACE(p) {
            if (!configured(*p) || !brings_area(*p) || has_area(s, end, " name=\"", 7, (*p)->area) ||
                !has_area(t, tag, " name=\"", 7, (*p)->stage))
                continue;
            span(b, copy, last);
            put(b, (*p)->world);
            copy = last;
            --extra;
        }
    }
    span(b, copy, end);
    return !extra && !b->full;
}

/* Front descriptions belong to the radar camera. The book already has the
 * forest rows, but the areas do not. Never duplicate an existing description. */
static int database(struct Buffer *b, const char *s, const char *end)
{
    int book = has_area(s, end, " area=\"", 7, "seaside_a") && has_area(s, end, " area=\"", 7, "woods_a");
    const char *here = func_00207F78();
    if (!book && !by_area(here)) return 0;
    const char *close = find(s, end, "</db>");
    if (close == end) return 0;
    const char *copy = s;
    static const char test[] = "<m birth=\"0/0\" idx=\"";
    if (book) {
        /* The forest has test entries with no birthday and a debug backdrop.
         * Replace these rows so the book and camera use the same description. */
        for (const char *t = s; (t = find(t, close, test)) < close; ++t) {
            const struct Place *p;
            int id = id_of(t + sizeof test - 1, close);
            if (!by_number(id, &p) || !discovered(p)) continue;
            span(b, copy, t);
            t = find(t, close, "/>");
            if (t == close) return 0;
            copy = t + 2;
        }
    }
    span(b, copy, close);
    int added = 0;
    EACH_PLACE(p) {
        if (!enabled(*p) || (!book && !same((*p)->area, here)) || !discovered(*p))
            continue;
        EACH_APE(m, *p) {
            const char *id = scratch;
            while ((id = find(id, b->at, " idx=\"")) < b->at) {
                id += 6;
                if (id_of(id, b->at) == m->number) break;
            }
            if (id < b->at) continue;
            put(b, "<m birth=\""); put(b, m->birthday);
            put(b, "\" idx=\""); number(b, m->number);
            put(b, "\" area=\""); put(b, (*p)->area);
            put(b, "\" mad=\"2\" aggr=\"2\" alert=\"3\" abil=\"ひっかき\" charm=\"false\" anim_b=\"");
            put(b, m->back); put(b, "\" spd=\"3\" col=\""); put(b, m->color);
            put(b, "\" anim_f=\""); put(b, m->front); put(b, "\"/>");
            ++added;
        }
    }
    span(b, close, end);
    return added && !b->full;
}

AE3_WRAP(s32, func_0036C3B4, (void *reader, const char *text, s32 size, s32 last)) /* XmlReader_parse */
{
    if (!last || size <= 0 || size > capacity || !text)
        return AE3_NEXT(func_0036C3B4)(reader, text, size, last);
    const char *end = text + size, *root = text;
    if (starts(root, end, "<?xml")) {
        root = find(root, end, "?>");
        if (root != end) root += 2;
    }
    int is_map = starts(root, end, "<map><s n=\"");
    int is_world = starts(root, end, "<world stage_num=\"");
    int is_db = starts(root, end, "<db>") && playable();
    if (is_map || is_world || is_db) {
        int any = 0;
        EACH_PLACE(p)
            any |= configured(*p);
        if (any) {
            if (is_map) {
                /* MonkeyMapReader holds its current stage name at +0x10.
                 * Its end tag constructs the list during this call. */
                struct GuestMap plan;
                plan.stage = (const char *)reader + 0x10;
                plan.pending = 0;
                if (plan_map(&plan, text, end)) {
                    begin_guest_map(&plan);
                    s32 result = AE3_NEXT(func_0036C3B4)(reader, text, size, last);
                    map_ready(finish_guest_map(result == 1));
                    return result;
                }
                map_ready(0);
            } else {
                if (!scratch) scratch = ae3_memory(capacity, 16);
                if (scratch) {
                    struct Buffer b = {scratch, scratch + capacity, 0};
                    if (is_world ? world(&b, text, end) : database(&b, text, end))
                        return AE3_NEXT(func_0036C3B4)(reader, scratch, b.at - scratch, last);
                }
            }
        }
    }
    return AE3_NEXT(func_0036C3B4)(reader, text, size, last);
}

/* The map stays in area order for the radar. The book has its own copy of a
 * stage. Move each guest to the back of that copy before the first page is
 * chosen. Working backwards preserves the order of both groups. */
struct BookEntry { s32 number, color; };
struct BookStage { struct BookEntry *rows; s32 count; };
AE3_WRAP(void, func_00535B14, (void *menu, struct BookStage *stage, s32 onlyCaught)) /* MonkeyList_setStage */
{
    if (stage && playable()) {
        int end = stage->count;
        for (int i = end - 1; i >= 0; --i) {
            struct BookEntry guest = stage->rows[i];
            if (!by_number(guest.number,NULL)) continue;
            --end;
            for (int j = i; j < end; ++j)
                stage->rows[j] = stage->rows[j+1];
            stage->rows[end] = guest;
        }
#ifdef NGP_TEST_BUILD
        if (stage->count)
            ae3_log("Counts book ordinary=%d total=%d last=%d",end,stage->count,stage->rows[stage->count-1].number);
#endif
    }
    AE3_NEXT(func_00535B14)(menu,stage,onlyCaught);
}
