#include "borrow.h"

/* A second block of ice, for a monkey in the winter coat that is loaded here and that nobody wears. The makers had a second block and a monkey for it
 * (fsaru2_ice_d, ape_10) on a part of the map that is gone; this one stands on the island that everybody crosses. The finished block of 164 is the pattern. */
static const struct Guest friend[] = {
    {"ape_ice_coat", NULL, 550, 165, 507, "黄", "ape_nrm_lookrb_b", "ape_nrm_lookl_b", "1/31",
     .copy = "ape_ice_09", .process = "bailout_esc", .body = "ape_bour_body_c"},
    {0}
};
static const struct Point spots[] = {
    {.name = "ngp_fsaru_ice_d", .x = 75, .y = 5.2f, .z = 165, .width = 1, .height = 1, .depth = 1, .rotation = {0, -0.30f, 0, 0.95f}},
    {.name = "ape_ice_coat", .x = 75, .y = 7.6f, .z = 165},
    {0}
};

static int ready(void)
{
    return model_exists("a_ice_d_frsaru1") && model_exists("a_ice_c_bi_hahen1") && model_exists("a_ice_c_bi_hahen2") &&
           model_exists("a_ice_c_bi_hahen3") && model_exists("ape_bour_body_c");
}

const struct Place icebox = {
    .id = icebox_id, .tick = "faces", .stage = "iceland", .area = "iceland_d", .guests = friend, .points = spots, .prepare = ready,
    .after = "if get_capture_flag(550)==false then\n"
             " new_ent('Breakable',{name='ngp_fsaru_ice_d',model_name='a_ice_d_frsaru1',tag_name='ngp_fsaru_ice_d',\n"
             "  effect_after_broken='fx_stg_com_smoke_snow',model_name_particle_0='a_ice_c_bi_hahen1',\n"
             "  model_name_particle_1='a_ice_c_bi_hahen2',model_name_particle_2='a_ice_c_bi_hahen3',piece_desc_namespace='piece_00'})\n"
             " new_ent('Generator',{name='ngp_coat_gen',watch_trigger_name='ngp_fsaru_ice_d',ev_type='Monkey',flg_transmitter=true},\n"
             "  {name='ape_ice_coat',tag_name='ape_ice_coat'})\n"
             " new_ent('Controller',{name='ngp_coat_se'},c_order(1,c_ctrl('trig_wait',{name='ngp_fsaru_ice_d',flag=true}),\n"
             "  c_ctrl('se',{name='st_brk_ice',target_name='ngp_fsaru_ice_d'})))\n"
             "end"
};

/* The monkeys' walking mesh of this island ends before his block. Like 164 he has to leap out, and the leap ends at the position of the step <name>_init in the
 * area's table of steps. That table has the one line for 164; it gets a second one, on the mesh in front of the hero's way. */
struct Steps {
    s32 names, name_offset, links, link_offset, count, offsets[2], unused;
    struct Action step[2];
};
_Static_assert(sizeof(struct Steps) == 192, "table of steps");

void *icebox_steps(void *table) /* hooks.c */
{
    static struct Steps longer;
    const struct Steps *file = table;
    s32 bytes;
    if (!file || !playable() || !is_here(&icebox, func_00207F78()) ||
        file_in("/stage/iceland_d", "asq", "actionseq", &bytes) != file || bytes < 32 + (s32)sizeof(struct Action) ||
        file->count != 1 || file->names || file->links || file->offsets[0] != 32 ||
        !same(file->step[0].name, "ape_ice_08_init"))
        return table;
    longer = (struct Steps){0, sizeof longer, 0, sizeof longer, 2, {32, 112}, 0, {file->step[0], file->step[0]}};
    name32(longer.step[1].name, "ape_ice_coat_init");
    longer.step[1].from[0] = 41;
    longer.step[1].from[2] = 115;
    return &longer;
}
