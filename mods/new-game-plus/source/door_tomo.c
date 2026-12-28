#include "tunnel.h"

/* Backing out to the highway leaves the old shortcut open for the whole visit. */
static int from_highway(void)
{
    return !solved(&tunnel, crossed) && !visited(&tunnel) &&
           placed("load_CtoD") && placed("player_c2") && tunnel_door_ready();
}

const struct Door tomo_c_in = {
    .place = &tunnel, .area = "tomo_c", .instead = "tomo_e", .keep_signal = 1, .prepare = from_highway,
    .filter = "return function(k,t) if k=='ChangeArea' and t.name=='warp_CtoE' and t.box_name=='load_CtoD' "
              "and t.next_area_name=='tomo_e' and t.next_spawn_name=='player_e1' then "
              "t.next_area_name='tomo_d' t.next_spawn_name='player_d1' end return true end"
};

/* One voluntary trip from the factory per visit, even if he walks all the way back to C. */
static int from_factory(void)
{
    return solved(&tunnel, crossed) && !tunnel_came_from_factory() &&
           placed("load_EtoD") && placed("player_e1") && tunnel_door_ready();
}

const struct Door tomo_e_back = {
    .place = &tunnel, .area = "tomo_e", .instead = "tomo_c", .keep_signal = 1, .prepare = from_factory,
    .filter = "return function(k,t) if k=='ChangeArea' and t.name=='warp_EtoC' and t.box_name=='load_EtoD' "
              "and t.next_area_name=='tomo_c' and t.next_spawn_name=='player_c2' then "
              "t.next_area_name='tomo_d' t.next_spawn_name='player_d2' end return true end"
};
