#include "ground.h"

static const struct Guest team[] = {
    {"ape_wod_11", NULL, 368, 368, 392, "黄", "ape_nrm_lookl_b", "ape_nrm_lookl_b", "5/4"},
    {"ape_wod_12", NULL, 369, 369, 393, "黄", "ape_nrm_jmp_b", "ape_nrm_lookl_b", "5/5"},
    {0}
};
static const struct Guest flier[] = {
    {"ape_wod_09", "ape_wod_09_a", 366, 366, 51, "黄", "ape_nrm_jmp_b", "ape_nrm_jmp_b", "5/6"},
    {0}
};
const struct Place meadow = {
    .id = meadow_id, .tick = "faces", .stage = "woods", .area = "woods_a", .guests = team,
    .after = "new_ent('Monkey',{name='ape_wod_11',tag_name='ape_wod_11'})\n"
             "new_ent('Monkey',{name='ape_wod_12',tag_name='ape_wod_12'})"
};
const struct Place grove = {
    .id = grove_id, .tick = "faces", .stage = "woods", .area = "woods_b", .guests = flier,
    .after = "new_ent('Monkey',{name='ape_wod_09',tag_name='ape_wod_09'})"
};
