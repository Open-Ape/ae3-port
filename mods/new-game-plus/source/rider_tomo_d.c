#include "tunnel.h"
#include "borrow.h"
#include "rider_tomo_d.h"

/* The row is the makers' ape_tom_15 of this area: plain body, afro and yellow trousers.
 * ape_tom_14, which the plan names, has another body and no trousers. */
const struct Guest rider[] = {
    {"ape_tom_15", NULL, 555, 297, 297, "黄", "ape_nrm_lookl_b", "ape_nrm_jmp_b", "9/27"},
    {0}
};

/* This area's file of actions is empty. One row, in the form of heaven_d's ape_hev_16_init: he stays
 * on the thing named second until the trigger named first is set. */
struct Actions {
    u32 names, strings, edges, links, count, offsets[3];
    struct Action row;
    char words[4][32];
    u16 next[8];
};
_Static_assert(sizeof(struct Actions) == 256, "layout of heaven_d's file");

/* area_load reads the area's one action table before running its setup script. */
static int prepared;
int rider_ready(void) { return prepared; }
const void *tunnel_actions(const void *raw)
{
    const struct Actions *file = raw;
    static _Alignas(16) struct Actions ride = {
        .names = 4, .strings = 0x70, .edges = 1, .links = 0xF0, .count = 1, .offsets = {0x20},
        .row = {.name = "ape_tom_15_init", .from = {RIDER_X, RIDER_Y, RIDER_Z, 1}, .to = {0, 0, 1, 1},
                .args = 2, .arg = 0, .verbs = 2, .verb = 2, .links = 1, .link = 0},
        .words = {"ngp_ride_end", "block6_tomo_d", "!snap_stay", "ape_nrm_lookl_b"}
    };
    s32 bytes;
    prepared = enabled(&tunnel) && playable() && same(func_00207F78(), tunnel.area) && file &&
               file_in("/stage/tomo_d", "asq", "actionseq", &bytes) == file && bytes >= 32 &&
               !file->names && file->strings == 32 && !file->edges && file->links == 32 && !file->count;
    if (prepared) return &ride;
    return raw;
}
