/* The camera on its tripod. In every finished stage a film begins when somebody steps on its pedal. This stage has no film, so whoever looks
 * through it here sees what is to be done: the parasol, the show on the cliff, and the hut far out in the sea. */
#include "village.h"
#include "scene.h"

static const struct { f32 eye[3], at[3]; } views[] = {
    {{20, 95, -360}, {165, 40, -600}},           /* the handle on the beach, and the parasol above it */
    {{-438, 130, -532}, {-557, 116, -445}},      /* the empty stage and the cave beyond it */
    {{650, 74, -62}, {769, 64, -118}},           /* the hut */
};
enum { SECONDS = 2 };                            /* each. The hero stands still during a look (scene.c) */
static unsigned next;                            /* of the views. Behind the last one he has to step on the pedal anew */
static f32 left, energy;

void telescope_step(void) /* before StagePlaying_update, see hooks.c */
{
    static const _Alignas(16) char pedal[32] = "sw_peep";
    const u8 *self = enabled(&palace) && playable() && same(func_00207F78(), palace.area) ? func_0020B150(pedal) : NULL;
    const f32 *life = (const f32 *)(D_00649910 + 8);
    if (!self || !self[0x5f4]) {                 /* RangeSwitchEntity.trigger.on */
        if (left > 0) look(views[0].eye, views[0].at, 0);
        next = 0;
        left = 0;
        return;
    }
    if (left > 0) {
        left -= D_00635488;
        if (D_006496F8.pressed || *life < energy) { /* any button ends it, and so does a robot */
            look(views[0].eye, views[0].at, 0);
            next = COUNT(views);
            left = 0;
        }
        if (left > 0) return;
    }
    if (next == COUNT(views) || (u8)func_0026CC60() || (u8)func_0037D360()) return;
    look(views[next].eye, views[next].at, SECONDS);
    left = SECONDS;
    energy = *life;
    ++next;
}
