#include "machines.h"

/* The dragon's hall: a machine in each of the two dark windows, where his knights come from today. */

static const struct Point windows[] = {
    {.name = "enemy_ngp_w0", .x = -97.4f, .y = 83.0f, .z = 212.1f, .width = 1, .height = 1, .depth = 1,
     .lines = {"zak_gen_nrm", "GEN_PARAM ngp_hall", "GEN_TARGET zako0_target"}, .rotation = {0, 0.189f, 0, 0.982f}},
    {.name = "enemy_ngp_w1", .x = 97.8f, .y = 83.0f, .z = 212.2f, .width = 1, .height = 1, .depth = 1,
     .lines = {"zak_gen_nrm", "GEN_PARAM ngp_hall", "GEN_TARGET zako1_target"}, .rotation = {0, -0.189f, 0, 0.982f}},
    {0}
};
const struct Place dragon = {.id = dragon_id, .tick = "battles", .stage = "boss1", .area = "boss1_a", .points = windows};

/* The jungle bath: a machine on the rock in the middle, beside the pool. It throws the two robots that stand nearest today. */

static const struct Point bath[] = {
    {.name = "enemy_ngp_bath", .x = 140, .y = 139.4f, .z = -60, .width = 1, .height = 1, .depth = 1,
     .lines = {"zak_gen_nrm", "GEN_PARAM ngp_nest", "GEN_TARGET ngp_bath_to"}, .rotation = {0, -0.7826f, 0, 0.6225f}},
    {.name = "ngp_bath_to", .x = 75, .y = 139.4f, .z = -75, .width = 1, .height = 1, .depth = 1},
    {0}
};
const struct Place junglebath = {.id = junglebath_id, .tick = "battles", .stage = "onsen", .area = "onsen_e", .points = bath};
const struct Nest bath_nest = {
    .place = &junglebath, .reward = {REWARD_BATH},
    .machines = {"enemy_ngp_bath"}, .instead = {"enemy1", "enemy3"}, .others = {"enemy2", "enemy4"},
    .reach = 230, .first = 0.8f, .every = 6, .after_hit = 4, .own = 3, .all = 4, .treasure = 1
};

/* The factory: two machines that face each other on the floor where two robots stand today, enemy2 in the west and enemy1 in the
 * east. */

static const struct Point factory_floor[] = {
    {.name = "enemy_ngp_f0", .x = -320, .y = 0, .z = -240, .width = 1, .height = 1, .depth = 1,
     .lines = {"zak_gen_nrm", "GEN_PARAM ngp_nest", "GEN_TARGET ngp_f0_to"}, .rotation = {0, 0.7071f, 0, 0.7071f}},
    {.name = "enemy_ngp_f1", .x = -180, .y = 0, .z = -240, .width = 1, .height = 1, .depth = 1,
     .lines = {"zak_gen_nrm", "GEN_PARAM ngp_nest", "GEN_TARGET ngp_f1_to"}, .rotation = {0, -0.7071f, 0, 0.7071f}},
    {.name = "ngp_f0_to", .x = -270, .y = 0, .z = -240, .width = 1, .height = 1, .depth = 1},
    {.name = "ngp_f1_to", .x = -230, .y = 0, .z = -250, .width = 1, .height = 1, .depth = 1},
    {0}
};
const struct Place factory = {.id = factory_id, .tick = "battles", .stage = "tomo", .area = "tomo_e", .points = factory_floor};
const struct Nest factory_nest = {
    .place = &factory, .reward = {REWARD_FACTORY_WEST, REWARD_FACTORY_EAST},
    .machines = {"enemy_ngp_f0", "enemy_ngp_f1"}, .instead = {"enemy2", "enemy1"},
    .reach = 170, .first = 0.8f, .every = 7, .after_hit = 4, .own = 2, .all = 4, .treasure = 0
};
extern const struct Nest bath_nest;
const struct Nest *const nests[] = {&bath_nest, &factory_nest, 0};
