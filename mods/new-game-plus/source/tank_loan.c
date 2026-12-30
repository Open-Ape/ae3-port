/* Borrow from the field behind the gate only on the drive from the village.
 * Entry records the previous area before the stage directory is loaded. */
#include "tank.h"
#include "borrow.h"

static int tank_rides(const char *area) { return is_here(&tank, area); }

const struct Source tank_vehicle = {
    tank_rides, NULL, NULL, "/stage/snowfesta_f/character.pck.sz", "/stage/snowfesta_f/character.pck",
    "/stage/snowfesta_f", "character", 13, 2900000, { /* with the gate 5.5 MB: the snow field itself needs the rest */
        {"tank", "i3r", 258565},
        {"vh_tnk_akie_64", "tm2", 2176},
        {"vh_tnk_det", "tm2", 640},
        {"vh_tnk_mark_03", "tm2", 2176},
        {"vh_tnk_mark_a", "tm2", 640},
        {"vh_tnk_tx01", "tm2", 66624},
        {"vh_tnk_tx02", "tm2", 2112},
        {"vh_tnk_tx03", "tm2", 2112},
        {"2d_aim_tank", "tm2", 2176},
        {"tank", "chb", 1472},
        {"col_tank", "i3c geom=tank parent=", 244},
        {"pl_b_nrm_vcl_w_tnk", "i3m", 0},
        {"pl_g_nrm_vcl_w_tnk", "i3m", 0},
    }
};
const struct Source tank_gate = {
    tank_rides, NULL, NULL, "/stage/snowfesta_f/bg.pck.sz", "/stage/snowfesta_f/bg.pck",
    "/stage/snowfesta_f", "bg", 9, 2600000, {
        {"f_tankkabe01", "tm2", 87136},
        {"twall1", "i3r prio=1000 start=0 end=10000", 2047},
        {"twall1_col_tankkabe1", "i3c geom=twall1 parent=twall1", 244},
        {"twall1", "chb", 925},
        {"twall2", "i3r prio=1000 start=0 end=10000", 14227},
        {"twall_p0", "i3r prio=1000 start=0 end=10000", 5775},
        {"twall_p1", "i3r prio=1000 start=0 end=10000", 5775},
        {"twall_p2", "i3r prio=1000 start=0 end=10000", 4191},
        {"twall2", "i3m", 640},
    }
};

int tank_files(void) { return can_borrow(&tank_vehicle) && can_borrow(&tank_gate); }
int tank_loaded(void) { return is_borrowed(&tank_vehicle) && is_borrowed(&tank_gate); }
