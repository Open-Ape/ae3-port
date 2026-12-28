#include "way_space_c.h"

/* The robot loads its eight displays on mounting and releases them on
 * dismount. Its boost gauge (slot 1) uses the counter's corner. Let both
 * displays update normally and remove only this picture's counter sprites. */
struct RobotHud { u8 other[0x44]; void *layouts[8]; };
struct CounterHud { void *layout; };
extern const struct RobotHud *D_006AFB14;
extern const struct CounterHud *D_00692004;
extern void func_0038DA5C(void *, s32); /* Layout_clearFlags */

AE3_ON(before_picture, (void))
{
    if (!D_006AFB14 || !D_006AFB14->layouts[1] || !D_00692004 || !D_00692004->layout) return;
    if (!in_play(&hall)) return;
    func_0038DA5C(D_00692004->layout, 8); /* SPRITE_DRAWN_NOW */
}

static int entrance(void)
{
    if (visited(&hall) || !placed("load_BtoC") || !placed("player_b4")) return 0;
    if (hall_unfinished()) return 1;
    EACH_APE(m, &hall)
        if (!D_00649910[0xcc + m->number]) return 1;
    return 0;
}

static int ready(void)
{
    char tag[] = "panel_A1";
    if (!model_exists("a_spc_c_panel1") || !placed("load_CtoB") || !placed("player_clear") ||
        !placed("player_default") || !placed("player_c1") || !placed("player_c2") || !placed("player_c3"))
        return 0;
    for (tag[6] = 'A'; tag[6] <= 'I'; ++tag[6])
        for (tag[7] = '1'; tag[7] <= '7'; ++tag[7])
            if (!placed(tag))
                return 0;
    return 1;
}

static const struct Point starts[] = {
    {.name = "player_clear", .x = -100, .y = 31, .z = 451},
    {0}
};
/* The robot creates its rider. Its two names are the mounted and dismounted
 * profiles of one monkey. Never change the Western's byte at 318. */
static const struct Guest crew[] = {
    {"ape_spa_07", "ape_spa_07_a", 361, 318, 343, "黄", "ape_nrm_safe_b", "ape_nrm_kusyami_b", "4/3"},
    {"ape_spa_08", NULL, 319, 319, 272, "白", "ape_nrm_lookf_b", "ape_nrm_lookf_b", "7/2"},
    {"ape_spa_09", NULL, 320, 320, 342, "無", "ape_dir_wat2_b", "ape_dir_wat2_b", "8/8"},
    {0}
};

const struct Door hall_door = {
    .place = &hall, .area = "space_b", .instead = "space_g", .prepare = entrance,
    .filter = "return function(k,t)\n"
              " if k=='ChangeArea' and t.box_name=='load_BtoC' and t.next_area_name=='space_g' then\n"
              "  t.name='warp_BtoC' t.next_area_name='space_c' t.next_spawn_name='player_c1'\n"
              " end return true end",
};

const struct Place hall = {
    .id = hall_id, .tick = "hall", .stage = "space", .area = "space_c", .guests = crew, .points = starts,
    .after = "local letters={'A','B','C','D','E','F','G','H','I'}\n"
             "for row=1,7 do for col=1,9 do\n"
             " local p='panel_'..letters[col]..row\n"
             " new_ent('Collidable',{name=p,tag_name=p,model_name='a_spc_c_panel1'})\n"
             "end end\n"
             "new_ent('Monkey',{name='ape_spa_08',tag_name='ape_spa_08'})\n"
             "new_ent('Monkey',{name='ape_spa_09',tag_name='ape_spa_09'})",
    .prepare = ready, .back = &(const struct Back){"space_b", "player_b4"},
    .old_door = &ring_door, .begin = hall_begin, .step = hall_step, .death = hall_death,
    .open_riddle = hall_unfinished,
    .flags = {"enter_space_c", "monkeyrobot_space_c", "sw_kabe_spc_c"}
};
