#include "tank.h"

static int offer(void)
{
    tank_trail(0);
    if (visited(&tank) || solved(&tank,0)) return 0;
    int ok = tank_files() && placed("load_CtoD") && placed("seek_CtoD") && placed("player_c2")
        && func_0036EED0() > 1048576;
    ae3_log("Tank: village offer %d, largest %d", ok, func_0036EED0());
    tank_trail(ok);
    return ok;
}

/* Whoever has heard the call beside the tank finds a phone behind the gate that does not ring for him any more. It still answers. */
static int told(void) { return tank_told && tank_story(); }
const struct Door tank_phone = {
    .place=&tank, .area="snowfesta_f", .allow_refused=1, .prepare=told,
    .filter="return function(k,t) if k=='PhoneAntenna' and t.name=='p00_r_snw_f' then "
            "t.mascinery_type='transmitter' end return true end"
};

const struct Door tank_in = {
    .place=&tank, .area="snowfesta_c", .instead="snowfesta_f", .when=tank_story, .prepare=offer,
    .filter="return function(k,t) if k=='ChangeArea' and t.name=='warp_CtoF' and "
            "t.box_name=='load_CtoD' and t.next_area_name=='snowfesta_f' and t.next_spawn_name=='player_f' then "
            "t.next_area_name='snowfesta_d' t.next_spawn_name='ngp_tank_start' end return true end"
};
