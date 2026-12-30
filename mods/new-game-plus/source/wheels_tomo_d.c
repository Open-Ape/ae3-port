#define AE3_EXACT /* chipItems_put takes a whole vector. */
#include "wheel.h"
#include "wheels_tomo_d.h"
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

/* The original damage volume cannot stop an invulnerable player. Use the
 * tunnel's own solid block inside each rotor, never a push or a teleport. */
static const _Alignas(16) char guards[2][32] = {"ngp_blades1", "ngp_blades2"};
static int brake, first, supplied;
static f32 refill;
static struct { int fields; f32 step; } stops[2];
void fans_enter(int reverse)
{
    brake = reverse;
    stops[0].fields = stops[1].fields = -1;
    first = 1;
    supplied = 0;
    refill = 0;
}

enum { ENERGY_SMALL = 10, ENERGY_FULL = 11 };
extern u8 *D_006478D0;
extern void func_002076E0(u128, s32); /* chipItems_put */

/* The small battery gives ten of the hundred needed to change. Let the hero
 * wait on the firing spot for another, one at a time, even from empty. */
static void energy(void)
{
    static const union { f32 v[4]; u128 word; } spot = {{FAN_WHEEL_X - 16, 6, FAN_WHEEL_Z + 16, 1}};
    const f32 interval = 0.5f;
    u8 *pool = D_006478D0;
    if (!pool) return;
    /* Don't extend a suit indefinitely or fill extra stock on the spot. */
    if (supplied && (*(s32 *)(D_00649910 + 12) || *(f32 *)(D_00649910 + 20) >= 100)) return;
    if (refill > 0) {
        refill -= D_00635488;
        return;
    }
    const u8 *chips = *(u8 **)(pool + 0x74);
    const s16 *used = *(s16 **)(pool + 0x78);
    s32 count = *(s32 *)(pool + 0x7c);
    for (int i = 0; i < count; ++i) {
        const u8 *item = chips + 0x180 * used[i];
        const f32 *position = (const void *)(item + 0xa0);
        /* A combo can upgrade a live battery in place. */
        s32 kind = *(const s32 *)(item + 0x2c);
        if ((kind == ENERGY_SMALL || kind == ENERGY_FULL) &&
            position[0] == spot.v[0] && position[2] == spot.v[2]) {
            refill = interval;
            supplied = 1;
            return;
        }
    }
    func_002076E0(spot.word, ENERGY_SMALL);
    if (*(s32 *)(pool + 0x7c) > count) {
        supplied = 1;
        refill = interval;
    }
}

int fans_locked(void)
{
    return !brake && wheel_owned() && func_0020B130(wheels[1]) != NULL;
}

void fans_step(const f32 *at)
{
    const u8 *wheel = func_0020B130(wheels[1]);
    if (!wheel || !wheel_owned()) return;
    /* A checkpoint or the factory can put the player on the far side.
     * Never restart inside the duct, even after the fifteen seconds. */
    if (first) {
        if (at[2] < -120) brake = 1;
        first = 0;
    }
    if (*(const s32 *)(wheel + 0xe4) == 2) brake = 1;
    else if (at[2] > -120) brake = 0;
    if (at[2] > -120 && at[2] < 250) energy();
}

/* A Collidable block measures 32 from side to side, with its origin at the
 * top. Cover the full 77-unit bore. The fan supplies the visible model. */
static void barrier(int n, int solid)
{
    u8 *block = func_0020B130(guards[n]);
    if (block) {
        u8 *model = *(u8 **)(block + 0x1a0);
        if (model) model[0x30] = 0;
        f32 *scale = (void *)(block + 0x80);
        scale[0] = scale[1] = 3;
        scale[2] = 1;
        block[0x26c] = solid;
    }
}

/* The two blades line up every quarter turn. The second housing is
 * rolled 75.5 degrees, so use the other pair of poses for that fan.
 * Let the hero and camera pass underneath the stopped blades.
 * A straight ramp in speed travels the sum of 1 through N equal steps. */
static f32 coast(int n, f32 time, f32 speed)
{
    if (D_00635488 <= 0) return speed;
    if (stops[n].fields < 0) {
        /* RangeSwitch starts at 1 on entry and reaches 4 on approach. */
        if (speed < 1) speed = 1;
        f32 left = (n ? 1.262f : 0.512f) - time;
        /* The native track loops in three seconds. */
        for (int i = 0; i < 3 && left < 0.30f * speed; ++i) left += 1.5f;
        int fields = (int)(2 * left / (speed * D_00635488));
        if (fields < 1) fields = 1;
        stops[n].fields = fields;
        stops[n].step = 2 * left / (D_00635488 * fields * (fields + 1));
    }
    if (!stops[n].fields) return 0;
    return stops[n].step * stops[n].fields--;
}

AE3_WRAP(void, func_0060228C, (u8 *fan))
{
    const char *name = (const char *)fan + 0x10;
    int n = same(name, "fun_a_tom_d1") ? 0 : same(name, "fun_a_tom_d2") ? 1 : -1;
    if (n >= 0 && in_play(&tunnel)) {
        int required = wheel_owned() && func_0020B130(wheels[1]) != NULL;
        /* Use RangeSwitch's motion speed. The original clock and both
         * counter-rotating blade tracks keep their phase through braking. */
        f32 *speed = (void *)(fan + 0x160);
        f32 step = 4 * D_00635488;
        if (required && brake) *speed = coast(n, *(const f32 *)(fan + 0x650), *speed);
        else {
            stops[n].fields = -1;
            *speed = !required ? 1 : *speed + step < 4 ? *speed + step : 4;
        }
        barrier(n, required && *speed > 0);
        const u8 *switches = *(u8 **)(fan + 0x8c8);
        int safe = required && brake;
        if (switches && (!!switches[4] == safe)) {
            static const _Alignas(16) char on[32] = "sensor_on", off[32] = "sensor_off", empty[32] = "";
            func_0037AC30(name, safe ? off : on, empty);
        }
    }
    AE3_NEXT(func_0060228C)(fan);
}
