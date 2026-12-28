#include "charger.h"

/* The old punch and charger points overlap the four breakable pots. */
static const struct Point palace_floor[] = {
    {.name="ngp_handle", .x=390, .y=98.55f, .z=510, .rotation={0.5f,0.5f,0.5f,-0.5f}, .width=1, .height=1, .depth=1},
    {.name="ngp_machine", .x=390, .y=84.5f, .z=480, .rotation={0.23f,-0.39f,0,0.8916277f}, .width=1, .height=1, .depth=1},
    {.name="ngp_energy_tel", .x=350, .y=80, .z=470, .width=1, .height=1, .depth=1},
    {0}
};

static const char machine[] =
    "new_ent('RollerHandle',{name='ngp_crank',model_name='sw_kuru2',"
    "base_model_name='sw_kuru2_base',tag_name='ngp_handle',anim='sw_kuru2',"
    "prohibit_time=0.3,hit_ratio=0.4,recover_ratio=6.5})\n"
    "new_ent('EnergyCharger',{name='ngp_charger',tag_name='ngp_machine',"
    "trigger_name='ngp_crank'})\n";

const struct Place energy = {
    .id = energy_id, .tick = "aki", .stage = "arabian", .area = "arabian_e",
    .points = palace_floor, .after = machine, .prepare = charger_ready
};

/* At z=-430 a child south of the crank falls off the cliff. Twenty units
 * inland all four approaches have ground. Turn both pieces a quarter turn
 * so the dispenser faces the crank and throws inland, away from the pots. */
static const struct Point terrace[] = {
    {.name="ngp_handle", .x=55, .y=62.66f, .z=-450, .rotation={0,0.70710678f,0.70710678f,0}, .width=1, .height=1, .depth=1},
    {.name="ngp_machine", .x=82, .y=50.53f, .z=-450, .rotation={0.16263456f,-0.9062476f,0.16263456f,0.3547043f}, .width=1, .height=1, .depth=1},
    {.name="ngp_energy_tel", .x=22, .y=42.8f, .z=-450, .width=1, .height=1, .depth=1},
    {0}
};

const struct Place energy_hong = {
    .id = energy_hong_id, .tick = "aki", .stage = "hong", .area = "hong_a",
    .points = terrace, .after = machine, .prepare = charger_ready
};

/* The crank pivots 14.05 units above the floor. */
static const struct Point toy_room[] = {
    {.name="ngp_handle", .x=-320, .y=14.05f, .z=510, .rotation={0.5f,0.5f,0.5f,-0.5f}, .width=1, .height=1, .depth=1},
    {.name="ngp_machine", .x=-320, .y=0, .z=480, .rotation={0.23f,-0.39f,0,0.8916277f}, .width=1, .height=1, .depth=1},
    {.name="ngp_energy_tel", .x=-350, .y=-4.5f, .z=500, .width=1, .height=1, .depth=1},
    {0}
};

const struct Place energy_toy = {
    .id = energy_toy_id, .tick = "aki", .stage = "toyhouse", .area = "toyhouse_e",
    .points = toy_room, .after = machine, .prepare = charger_ready
};
