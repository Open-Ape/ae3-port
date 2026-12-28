#include "borrow.h"

extern const char *func_002559A0(void); /* stageFiles_getDirectory */

int placed(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    if (D_00649D60 && func_0027240C(D_00649D60, key)) return 1;
    ae3_log("Missing position %s.", name);
    return 0;
}
int motion_exists(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    return func_0031B7BC(key) >= 0;
}

int model_exists(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    if (func_00253260(func_00253074(), key) >= 0) return 1;
    ae3_log("Missing model %s.", name);
    return 0;
}

static unsigned size_of(const struct Placement *row) { return sizeof *row + (row->count + (row->link != 0)) * 32; }
struct List { u32 count, offsets[]; };
struct Group { const struct Point *points; };

/* The table constructor copies each row. Reuse a single aligned buffer. Do
 * not assume that rows are contiguous or that the last row ends the file. */
static const struct List *extend(const struct List *list, const char *area, const struct Group *groups, unsigned n)
{
    enum { limit = 192 * 1024 };
    static struct List *out;
    s32 bytes;
    if (!list || file_in(func_002559A0(), "plc", "placeholder", &bytes) != list || bytes < 4)
        return NULL;
    unsigned length = (unsigned)bytes;
    if (list->count > 4096 || list->count > (length - 4) / 4) return NULL;
    if (!out) out = ae3_memory(limit, 16);
    if (!out) return NULL;
    unsigned count = list->count;
    for (unsigned i = 0; i < n; ++i)
        EACH_POINT(p, &groups[i]) count += !p->replace;
    unsigned offset = ((count + 1) * 4 + 15) & ~15u;
    out->count = 0;
    for (unsigned i = 0; i < list->count; ++i) {
        unsigned start = list->offsets[i];
        if ((start & 3) || start < 4 * (list->count + 1) ||
            start > length || length - start < sizeof(struct Placement)) return NULL;
        const struct Placement *old = (const struct Placement *)((const char *)list + start);
        if (old->count > 128) return NULL; /* ground-b: any nonzero link occupies one more line */
        unsigned size = size_of(old);
        if (offset + size > limit || size > length - start) return NULL;
        copy_bytes((char *)out + offset, old, size);
        out->offsets[out->count++] = offset;
        offset += size;
    }
    for (unsigned i = 0; i < n; ++i) {
        EACH_POINT(p, &groups[i]) {
            struct Placement *present = NULL;
            for (unsigned j = 0; j < out->count; ++j)
                if (same((const char *)out + out->offsets[j], p->name)) {
                    present = (struct Placement *)((char *)out + out->offsets[j]);
                    break;
                }
            if (p->replace) {
                if (present) {
                    present->pos[0] = p->x;
                    present->pos[1] = p->y;
                    present->pos[2] = p->z;
                } else ae3_log("Cannot move missing position %s in %s.", p->name, area);
                continue;
            }
            if (present) {
                ae3_log("The position %s exists already in %s.", p->name, area);
                continue;
            }
            struct Placement *row = (struct Placement *)((char *)out + offset);
            if (offset + sizeof *row + COUNT(p->lines) * 32 > limit) return NULL;
            *row = (struct Placement){.pos = {p->x, p->y, p->z, 1}, .rot = {0,0,0,1},
                                .scale = {p->width, p->height, p->depth, 1}, .shape = p->shape};
            name32(row->name, p->name);
            if (!p->shape) name32(row->label, p->name);
            for (unsigned j = 0; j < 4; ++j)
                if (p->rotation[j]) {
                    copy_bytes(row->rot, p->rotation, sizeof row->rot);
                    break;
                }
            for (unsigned j = 0; j < COUNT(p->lines) && p->lines[j]; ++j)
                name32(row->lines[row->count++], p->lines[j]);
            out->offsets[out->count++] = offset;
            offset += size_of(row);
        }
    }
    return out;
}

AE3_WRAP(void, func_00272294, (void *table, const struct List *file)) /* PlaceholderTable_construct */
{
    const char *area = func_00207F78();
    struct Group groups[PLACE_LIMIT + DOOR_COUNT];
    unsigned n = 0;
    prepare_words();
    if (playable()) {
        EACH_IN(area, p)
            if ((*p)->points && !unbuilt(*p))
                groups[n++].points = (*p)->points;
        EACH_DOOR(d)
            if ((*d)->points && door_here(*d, area))
                groups[n++].points = (*d)->points;
    }
    if (n) {
        const struct List *longer = extend(file, area, groups, n);
        if (longer) file = longer;
        else ae3_log("Cannot extend the place list in %s.", area);
    }
    AE3_NEXT(func_00272294)(table, file);
}
