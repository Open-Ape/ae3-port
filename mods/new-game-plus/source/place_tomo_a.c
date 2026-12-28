#include "wheel.h"

static struct Point points[] = {
    {.name="ngp_prize",.x=-608,.y=37,.z=-237,.width=1,.height=1,.depth=1},
    {.name="item_ngp_hero",.x=-590,.y=30,.z=-230,.lines={"energy_full"}},
    {0}
};

static const char terrace[] =
    "new_ent('LightHandler',{name='ngp_light_1'})\n"
    "new_ent('HeroSwitch',{name='ngp_wheel_1',tag_name='sw_hero',light_handler_name='ngp_light_1'})\n"
    "new_ent('Breakable',{name='ngp_prize',tag_name='ngp_prize',model_name='a_dummy1',sec_deactive=-1})\n"
    "new_ent('Controller',{name='ngp_coins'},c_order(1,"
    "c_ctrl('message_wait',{target_name='ngp_prize',message='earned'}),"
    "c_order(10,c_ctrl('message_b',{message='spawn',target_name='ngp_prize',param='chip1'}))))\n"
    "new_ent('Controller',{name='ngp_bell'},c_order(-1,"
    "c_ctrl('trig_wait',{name='ngp_wheel_1',flag=true}),"
    "c_ctrl('se',{name='COM2_SYS_Item_Get'}),"
    "c_ctrl('trig_wait',{name='ngp_wheel_1',flag=false})))\n";

const struct Place wheel = {
    .id = wheel_id, .tick = "aki", .stage = "tomo", .area = "tomo_a",
    .points = points, .prepare = wheel_ready, .begin = wheel_begin, .after = terrace
};

/* look-wheel: the game puts its Morph Energy back whenever an area is set up again, and this bottle does the same. */
void wheel_begin(void) { points[1].name[0] = wheel_owned() ? 'i' : 0; }
