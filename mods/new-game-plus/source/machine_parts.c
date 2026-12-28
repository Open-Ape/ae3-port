/* The machine lives in the onsen town and in the hall of the dragon. The bath and the factory borrow its parts, see borrow.c. The factory
 * has other robots, so there the one that is thrown comes along. */
#include "machines.h"
#include "borrow.h"

static int in_bath(const char *area) { return is_here(&junglebath, area); }
static int in_factory(const char *area) { return is_here(&factory, area); }

#define TOWN "/stage/onsen_c/character.pck.sz", "/stage/onsen_c/character.pck", "/stage/onsen_c", "character"
#define MACHINE \
    {"zak_gen_nrm", "i3r", 168701}, {"zak_gen_eye_o", "tm2", 2176}, {"zak_gen_nrm_body2_o", "tm2", 17472}, \
    {"zak_gen_nrm_gomi_o", "tm2", 8320}, {"zak_gen_nrm_head_o", "tm2", 9280}, {"zak_gen_nrm_win2_o", "tm2", 384}, \
    {"zak_gnd_nrm_head", "i3r", 18171}, {"zak_gen_nrm_std1_o", "i3m", 1452}, {"zak_gen_nrm_std2_o", "i3m", 1508}, \
    {"zak_gen_nrm_open_o", "i3m", 20024}, {"zak_gen_nrm_close_o", "i3m", 3544}, {"zak_gen_nrm_dmg1_o", "i3m", 4052}, \
    {"zak_gen_nrm_dmg2_o", "i3m", 4572}, {"zak_gen_eye_o01", "cl2 *", 128}, {"zak_gen_eye_o02", "cl2 *", 128}, \
    {"zak_gen_eye_o03", "cl2 *", 128}, {"zak_gen_eye_o04", "cl2 *", 128}, {"zak_gen_nrm", "chb", 896}, \
    {"col_zak_gen_nrm", "i3c geom=zak_gen_nrm parent=jnt_root", 660}, {"col_zak_gen_nrm", "i3c geom=zak_gen_nrm parent=jnt_zenmai", 676}

const struct Source bath_machine = {
    in_bath, NULL, &junglebath, TOWN, 20, 2400000, {MACHINE}
};
const struct Source factory_machine = {
    in_factory, NULL, &factory, TOWN, 40, 2400000, {
        MACHINE,
        {"zak_gnd_nrm", "i3r", 59998}, {"zak_gnd_nrm_b_body2", "tm2", 9280}, {"zak_gnd_nrm_std_o", "i3m", 2028}, {"zak_gnd_nrm_look_o", "i3m", 6612},
        {"zak_gnd_nrm_fnd_o", "i3m", 7044}, {"zak_gnd_nrm_walk_o", "i3m", 5116}, {"zak_gnd_nrm_run_o", "i3m", 5156},
        {"zak_gnd_nrm_stp_o", "i3m", 3852}, {"zak_gnd_nrm_atc_o", "i3m", 6920}, {"zak_gnd_nrm_dmghitF_o", "i3m", 1364},
        {"zak_gnd_nrm_dmghitB_o", "i3m", 1372}, {"zak_gnd_nrm_dmghitL_o", "i3m", 1380}, {"zak_gnd_nrm_dmghitR_o", "i3m", 1372},
        {"zak_gnd_nrm_birth_o", "i3m", 6060}, {"zak_gnd_nrm_chou2_o", "i3m", 6304}, {"zak_gnd_nrm_jump0_o", "i3m", 5264},
        {"zak_gnd_nrm_jump1_o", "i3m", 1324}, {"zak_gnd_nrm_jump9_o", "i3m", 5076}, {"zak_gnd_nrm", "chb", 2048}, {"zak_gnd_nrm", "anx", 448},
    }
};
