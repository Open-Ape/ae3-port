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

/* Ordinary pickups on the detours to the guests. The native placer reads
 * the first line of an item point on each area setup. */
static const struct Point *story_pickups(int place)
{
    /* Follow the shade around the peep camera, outside the crew's shot. */
    static const struct Point crew[] = {
        {.name="item_ngp_crew1", .x=-578, .y=85.75f, .z=256, .lines={"chip1"}},
        {.name="item_ngp_crew2", .x=-640, .y=93.25f, .z=302, .lines={"chip1"}},
        {0}
    };
    /* Mark the two lips of the cut in the cliff, then the turn to the Genie stage. */
    static const struct Point cliff[] = {
        {.name="item_ngp_cliff1", .x=-401, .y=109.25f, .z=-625, .lines={"chip1"}},
        {.name="item_ngp_cliff2", .x=-465, .y=109.25f, .z=-580, .lines={"chip1"}},
        {.name="item_ngp_genie",  .x=-510, .y=108.85f, .z=-532, .lines={"energy"}},
        {0}
    };
    /* At the foot of the stairs on the gunner's side of the ship. */
    static const struct Point deck[] = {
        {.name="item_ngp_stair", .x=-550, .y=58.85f, .z=-160, .lines={"energy"}},
        {0}
    };
    /* Turn from the last coin on the climb toward the cook beside the spit. */
    static const struct Point camp[] = {
        {.name="item_ngp_camp1", .x=-2919, .y=651.6f, .z=-1497, .lines={"chip1"}},
        {.name="item_ngp_camp2", .x=-2930, .y=651.6f, .z=-1540, .lines={"chip1"}},
        {0}
    };
    /* Follow the side aisles past the pews, cinema seats and train benches. */
    static const struct Point pews[] = {
        {.name="item_ngp_pews", .x=73, .y=2, .z=48, .lines={"energy"}},
        {0}
    };
    static const struct Point cinema[] = {
        {.name="item_ngp_aisle", .x=-123, .y=-4.55f, .z=20, .lines={"energy"}},
        {0}
    };
    static const struct Point train[] = {
        {.name="item_ngp_bench", .x=-947, .y=65.38f, .z=29, .lines={"energy"}},
        {0}
    };
    /* Uphill on the outside of the guard's bend. */
    static const struct Point bend[] = {
        {.name="item_ngp_bend", .x=25, .y=65.73f, .z=132, .lines={"energy"}},
        {0}
    };
    /* Between the tree and the sleeping monkey's hut. */
    static const struct Point snow[] = {
        {.name="item_ngp_hut", .x=-60, .y=2, .z=-173, .lines={"energy"}},
        {0}
    };
    /* On the floe behind the first frozen monkey, clear of both blocks. */
    static const struct Point floe[] = {
        {.name="item_ngp_floe", .x=-5, .y=9.43f, .z=166, .lines={"energy"}},
        {0}
    };
    /* Across from the step switch. The renewable supply stays at the fans. */
    static const struct Point steps[] = {
        {.name="item_ngp_steps", .x=54, .y=2, .z=575, .lines={"energy"}},
        {0}
    };
    /* By the lab wall opposite the side door, away from the panel. */
    static const struct Point lab[] = {
        {.name="item_ngp_lab", .x=-42, .y=32, .z=-702, .lines={"energy"}},
        {0}
    };
    switch (place) {
    case meadow_id:  return crew;
    case palace_id:  return cliff;
    case harbour_id: return deck;
    case campfire_id: return camp;
    case chapel_id:   return pews;
    case audience_id: return cinema;
    case carriage_id: return train;
    case grove_id:    return bend;
    case snowhut_id:  return snow;
    case icebox_id:   return floe;
    case tunnel_id:   return steps;
    case hall_id:     return lab;
    default:          return NULL;
    }
}

/* Mark an entrance only when the guest room beyond it is enabled. */
static const struct Point *approach_pickups(int destination)
{
    /* Keep the bridge spacing around the patrol and finish before the door. */
    static const struct Point bridge[] = {
        {.name="item_ngp_bridge1", .x=-20, .y=200.75f, .z=265, .lines={"chip1"}},
        {.name="item_ngp_bridge2", .x=-8, .y=200.75f, .z=308.4f, .lines={"chip1"}},
        {0}
    };
    /* One on the deck beside the raft and one before the gate crates. */
    static const struct Point jetty[] = {
        {.name="item_ngp_jetty", .x=-157, .y=13.85f, .z=1061, .lines={"chip1"}},
        {0}
    };
    static const struct Point crates[] = {
        {.name="item_ngp_crates", .x=-63, .y=2, .z=671, .lines={"chip1"}},
        {0}
    };
    switch (destination) {
    case hall_id:    return bridge;
    case palace_id:  return jetty;
    case harbour_id: return crates;
    default:         return NULL;
    }
}

AE3_WRAP(void, func_00272294, (void *table, const struct List *file)) /* PlaceholderTable_construct */
{
    const char *area = func_00207F78();
    struct Group groups[PLACE_LIMIT + DOOR_COUNT + 1];
    unsigned n = 0;
    prepare_words();
    if (playable()) {
        /* A guest place can also be active in Free Play and Time Attack. */
        const struct Point *items = NULL;
        int story = story_mode();
        EACH_IN(area, p) {
            if (unbuilt(*p)) continue;
            if ((*p)->points)
                groups[n++].points = (*p)->points;
            if (story && !items)
                items = story_pickups((*p)->id);
        }
        EACH_DOOR(d) {
            const struct Door *door = *d;
            if (!door_here(door, area)) continue;
            if (door->points)
                groups[n++].points = door->points;
            if (story && !items && !door->decoration && !unbuilt(door->place))
                items = approach_pickups(door->place->id);
        }
        if (items) groups[n++].points = items;
    }
    if (n) {
        const struct List *longer = extend(file, area, groups, n);
        if (longer) file = longer;
        else ae3_log("Cannot extend the place list in %s.", area);
    }
    AE3_NEXT(func_00272294)(table, file);
}
