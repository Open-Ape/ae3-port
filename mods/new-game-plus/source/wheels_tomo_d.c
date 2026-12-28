#include "tunnel.h"

/* The Spark targets enemies. Offer actual bursts to each nearby switch and let its onHit time the blows. */

static const _Alignas(16) char wheels[2][32] = {"ngp_tunnel_1", "ngp_tunnel_2"};
/* The area table survives a fall and is cleared at beginStage. The fan timer stays temporary. */
void tunnel_switched(const char *name)
{
    static const _Alignas(16) char out[32] = "ngp_steps_out";
    if (same(name, wheels[0]) && in_play(&tunnel))
        func_00371424(func_00271764(), out, 1);
}

const char *tunnel_light(const char *name)
{
    static const _Alignas(16) char lights[2][32] = {"ngp_light_2", "ngp_light_3"};
    for (unsigned i = 0; i < COUNT(wheels); ++i)
        if (same(name, wheels[i])) return lights[i];
    return NULL;
}

void tunnel_spark(void)
{
    if (!in_play(&tunnel))
        return;
    u8 *player = func_00221644();
    for (int i = 0; player && i < 2; i++) {
        u8 *wheel = func_0020B130(wheels[i]);
        if (!wheel || *(s32 *)(wheel + 0xE4) == 2) /* 2: it is on */
            continue;
        const f32 *a = (const void *)(player + 0x30), *b = (const void *)(wheel + 0x30);
        f32 x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        if (x * x + y * y + z * z < 40.0f * 40.0f)
            func_005DF9C8(wheel, player);
    }
}

/* While the second wheel is on, the fans run down within a second and stand still, so that one sees
 * that they are safe. Afterwards they start up again. */
AE3_WRAP(void, func_0060228C, (u8 *fan))      /* RangeSwitchEntity_update: moves the blades on by one field */
{
    static f32 rest[2];                       /* 0: they turn as always, 1: they stand */
    const char *name = (const char *)fan + 0x10;
    int n = same(name, "fun_a_tom_d1") ? 0 : same(name, "fun_a_tom_d2") ? 1 : -1;
    if (n >= 0 && enabled(&tunnel) && playable()) {
        const u8 *wheel = func_0020B130(wheels[1]);
        f32 dt = D_00635488, *r = &rest[n];
        if (!wheel) *r = 0;
        else if (*(const s32 *)(wheel + 0xE4) == 2) *r = *r + dt < 1 ? *r + dt : 1;
        else *r = *r > dt ? *r - dt : 0;
        *(f32 *)(fan + 0x650) -= dt * *r;
    }
    AE3_NEXT(func_0060228C)(fan);
}
