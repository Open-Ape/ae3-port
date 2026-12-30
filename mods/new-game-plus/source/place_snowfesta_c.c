#include "ground.h"

/* Hut 3 of the village. The makers left a hut for a monkey (a_snw_c_kamakura_saru) and a place beside this hut's opening (monkey1), which nothing uses.
 * He wears what the village wears. Broken open, he leaps out where the villager 99 slips in, and throws snowballs at whoever woke him. */
static const struct Guest sleeper[] = {
    {"ape_snw_saru", NULL, 549, 100, 100, "黄", "ape_nrm_kayui_b", "ape_nrm_lookf_b", "2/3",
     .copy = "ape_snw_08", .process = "bailout_esc"},
    {0}
};
static const struct Point inside[] = {
    {.name = "ape_snw_saru", .x = -13, .y = 2.4f, .z = -222, .width = 1, .height = 1, .depth = 1},
    {0}
};
static const char hut[] = "a_snw_c_kamakura_saru";

static int ready(void)
{
    /* After the snowball fight, a sleepy scratch and a look around. */
    waiting_motions("ape_snw_saru", 549, "ape_nrm_kayui_b", "ape_nrm_lookf_b");
    return placed("a_snw_c_kamakura3") && model_exists(hut) && model_exists("a_snw_c_kamakura_break");
}

const struct Place snowhut = {
    .id = snowhut_id, .tick = "faces", .stage = "snowfesta", .area = "snowfesta_c", .guests = sleeper, .points = inside,
    .prepare = ready,
    /* Its name stays: the villager looks for all five huts when he hides, and the script breaks and rewards it by this name. */
    .filter = "return function(k,t)\n"
              " if k=='Breakable' and t.name=='a_snw_c_kamakura3' and get_capture_flag(549)==false then\n"
              "  t.model_name='a_snw_c_kamakura_saru' t.shake_force=0.9\n"
              " end return true end",
    .after = "if get_capture_flag(549)==false then\n"
             " new_ent('Generator',{name='ngp_saru_hut',watch_trigger_name='a_snw_c_kamakura3',ev_type='Monkey',flg_transmitter=true},\n"
             "  {name='ape_snw_saru',tag_name='ape_snw_saru',seq_init='ape_snw_07_02_00'})\n"
             "end"
};

/* The fields of a breakable thing that count here (game/entity/BreakableEntity.h). */
struct Breakable {
    u8 pad[0x30];
    f32 x, y, z, w;
    u8 pad40[0x88 - 0x40];
    u8 broken;                      /* its trigger */
    u8 pad89[0x160 - 0x89];
    char model[32];
    u8 pad180[0x9C0 - 0x180];
    f32 since;                      /* seconds since the last push. It trembles for the first 0.15 */
};
_Static_assert(__builtin_offsetof(struct Breakable, broken) == 0x88 && __builtin_offsetof(struct Breakable, model) == 0x160 &&
               __builtin_offsetof(struct Breakable, since) == 0x9C0, "fields of a breakable thing");

/* Somebody turns over in his sleep when the hero comes near: half a second of trembling, then a rest. */
void snowhut_step(struct Breakable *self) /* before BreakableEntity_update, see hooks.c */
{
    static f32 time;
    if (enabled(&snowhut) && same(self->model, hut) && !self->broken) {
        const struct Breakable *hero = func_00221644();
        f32 dx = hero ? hero->x - self->x : 1000, dz = hero ? hero->z - self->z : 0;
        /* Start the first tremble on approach. A clock running across the whole village can miss the entire walk to the door. */
        if (dx * dx + dz * dz >= 80 * 80)
            time = 0;
        else {
            if (time < 0.5f && self->since > 0.13f)
                self->since = 0;
            time += D_00635488;
            if (time >= 2.6f)
                time = 0;
        }
    }
}

/* Villager 99 hides in the nearest hut that is whole. This one is taken: while he looks, it counts as broken. */
AE3_WRAP(s32, func_00576F5C, (void *route, s32 stop)) /* monkey_RouteProcess_chooseAction */
{
    static const _Alignas(16) char name[32] = "a_snw_c_kamakura3";
    struct Breakable *taken = enabled(&snowhut) && same(func_00207F78(), snowhut.area) ? func_0020B130(name) : NULL;
    if (!taken || taken->broken || !same(taken->model, hut))
        return AE3_NEXT(func_00576F5C)(route, stop);
    taken->broken = 1;
    s32 result = AE3_NEXT(func_00576F5C)(route, stop);
    taken->broken = 0;
    return result;
}
