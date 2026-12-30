#include "harbor.h"

static const struct Point gate_points[]={
    {.name="player_from_d",.x=-100,.y=1,.z=665,.rotation={0,.707107f,0,.707107f}},
    {.name="ngp_arch",.x=-142,.y=0,.z=660,.width=1,.height=1,.depth=1},
    {.name="ngp_heap",.x=-140,.y=.4f,.z=646,.width=1,.height=1,.depth=1},
    {.name="ngp_close",.shape=3,.x=-144,.y=10,.z=660,.width=25,.height=35,.depth=25},
    /* JP wall stood at x -140.1, exit begins at x -137. */
    {.name="ngp_exit",.shape=1,.x=-142,.y=14,.z=660,.width=10,.height=30,.depth=40},
    {0}
};

extern s32 func_0037AB94(const char *); /* isTriggerOn */
void harbor_gate_step(void)
{
    static const _Alignas(16) char open[32] = "ngp_open";
    if (same(func_00207F78(), "arabian_b") && enabled(&harbour) && playable() &&
        !solved(&harbour,2) && (u8)func_0037AB94(open))
        solve(&harbour,2);
}

/* Change only the initial gate state. Proximity, animation and the wait
 * for the panels to clear the opening belong to the game's controller. */
static char gate[] =
    "local open=0\n"
    "if open==0 then brk_box('ngp_heap','ngp_wood',1,'chip1') end\n"
    "new_ent('RangeSwitch',{name='ngp_near',box_name='ngp_close',bForceCastTouch2Player=true})\n"
    "new_ent('Controller',{name='ngp_open'},c_order(1,"
        "open==0 and c_ctrl('trig_wait',{name='ngp_heap',flag=true}) or c_ctrl('wait',{time=0}),"
        "c_ctrl('trig_wait',{name='ngp_near',flag=true}),"
        "c_ctrl('trig_access',{name='ngp_open',set_flag=true})))\n"
    "new_ent('RangeSwitch',{name='ngp_gate',tag_name='ngp_arch',model_name='a_ara_b_doa',"
        "anim_name='a_ara_b_doa_open',class_name='dependdoor',trigger_name='ngp_open',"
        "se_name_open='st_dor_woodslide'})\n"
    "new_ent('Controller',{name='ngp_pass'},c_order(1,"
        "c_ctrl('trig_wait',{name='ngp_open',flag=true}),c_ctrl('wait',{time=1}),"
        "c_ctrl('trig_access',{name='ngp_pass',set_flag=true})))\n"
    "new_ent('ChangeArea',{name='ngp_BtoD',box_name='ngp_exit',until_trigger_name='ngp_pass',"
        "next_area_name='arabian_d',next_spawn_name='player_d1'})\n";

static int intact(void)
{
    int open = solved(&harbour,2) || discovered(&harbour);
    gate[sizeof("local open=")-1] = open ? '1' : '0';
    return placed("ngp_exit") && placed("player_from_d") && placed("ngp_arch") &&
           placed("ngp_close") && model_exists("a_ara_b_doa") &&
           (open || (placed("ngp_heap") && model_exists("a_ara_b_box")));
}

const struct Door west_gate = {
    .place=&harbour, .area="arabian_b", .points=gate_points, .prepare=intact, .after=gate
};
