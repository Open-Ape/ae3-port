#include "tank.h"

static int offer(void)
{
    tank_trail(0);
    int largest = func_0036EED0();
    int ok = tank_files() && placed("load_CtoD") && placed("seek_CtoD") && placed("player_c2")
        && largest > 1048576;
    if (!ok) ae3_log("Tank: room files %d, largest free block %d, need over 1048576.", tank_files(), largest);
    tank_trail(ok);
    return ok;
}

/* Whoever has heard the call beside the tank finds a phone behind the gate that does not ring for him any more. It still answers. */
static int told(void) { return tank_told && tank_story(); }
const struct Door tank_phone = {
    .place=&tank, .area="snowfesta_f", .prepare=told, .decoration=1,
    .filter="return function(k,t) if k=='PhoneAntenna' and t.name=='p00_r_snw_f' then "
            "t.mascinery_type='transmitter' end return true end"
};

const struct Door tank_in = {
    .place=&tank, .area="snowfesta_c", .instead="snowfesta_f", .when=tank_story, .prepare=offer,
    .filter="return function(k,t) if k=='ChangeArea' and t.name=='warp_CtoF' and "
            "t.box_name=='load_CtoD' and t.next_area_name=='snowfesta_f' and t.next_spawn_name=='player_f' then "
            "t.next_area_name='snowfesta_d' t.next_spawn_name='ngp_tank_start' end return true end"
};
