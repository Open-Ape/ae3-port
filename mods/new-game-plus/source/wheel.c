#include "wheel.h"
#include "tunnel.h"
#include "borrow.h"
#include "calls.h"

static const _Alignas(16) char key[32] = "ngp_wheel_1";
static const _Alignas(16) char light[32] = "ngp_light_1";

int wheel_owned(void) { return *(s32 *)(D_00649910 + 0x1c + 6*4) == 2; }

/* The three models of the switch are only on the Japanese disc. Elsewhere a crank of the game stands in for them, under their names. */
static int native(void) { return ae3_has_file("stage/tomo_d/bg.pck"); }
static int wanted(const char *area) { return is_here(&wheel, area) && wheel_owned(); }
static int wants_wheel(const char *area) { return native() && wanted(area); }
static int wants_crank(const char *area) { return !native() && wanted(area); }

const struct Source hero_wheel = {
    wants_wheel, NULL, &wheel, "/stage/tomo_d/bg.pck.sz", "/stage/tomo_d/bg.pck", "/stage/tomo_d", "bg", 20, 2600000, {
        {"f_sw_hero01", "tm2", 87136},
        {"f_sw_hero04", "tm2", 6496},
        {"sw_hero_base", "i3r prio=1000 start=0 end=10000 anim_tex_node_0=sw_hero_wheel1_uv anim_tex_mat_0=sortOff__sw_hero04 anim_tex_layer_0=0 anim_tex_mod_u_0=0 anim_tex_mod_v_0=0", 79170},
        {"sw_hero_base_col_sw_hero_base1", "i3c geom=sw_hero_base parent=sw_hero_base", 6084},
        {"sw_hero_base_col_sw_hero_base2", "i3c geom=sw_hero_base parent=sw_hero_base", 2612},
        {"sw_hero_base_col_sw_hero_base3", "i3c geom=sw_hero_base parent=sw_hero_base", 2436},
        {"sw_hero_base_col_sw_hero_base4", "i3c geom=sw_hero_base parent=sw_hero_base", 2436},
        {"sw_hero_base_col_sw_hero_wheel2", "i3c geom=sw_hero_base parent=sw_hero_base", 3540},
        {"sw_hero_base", "chb", 1309},
        {"f_sw_hero02", "tm2", 6496},
        {"f_sw_hero05", "tm2", 6496},
        {"sw_hero_wheel", "i3r prio=1000 start=0 end=10000 anim_tex_node_0=sw_hero_wheel1_uv anim_tex_mat_0=sortOff__sw_hero02 anim_tex_layer_0=0 anim_tex_mod_u_0=0 anim_tex_mod_v_0=0 anim_tex_node_1=sw_hero_wheel2_uv anim_tex_mat_1=sortOn__sw_hero05 anim_tex_layer_1=0 anim_tex_mod_u_1=0 anim_tex_mod_v_1=0", 62222},
        {"sw_hero_wheel_col_sw_hero_wheel1", "i3c geom=sw_hero_wheel parent=sw_hero_wheel", 1796},
        {"sw_hero_wheel_col_sw_hero_wheel3", "i3c geom=sw_hero_wheel parent=sw_hero_wheel", 2836},
        {"sw_hero_wheel", "chb", 871},
        {"sw_hero_panel", "i3r prio=1000 start=0 end=10000", 2142},
        {"sw_hero_base_on", "i3m", 7612},
        {"sw_hero_base_off", "i3m", 388},
        {"sw_hero_wheel_on", "i3m", 5836},
        {"sw_hero_wheel_off", "i3m", 8428},
    }
};
const struct Source hero_crank = {
    wants_crank, NULL, &wheel, "/stage/arabian_c/bg.pck.sz", "/stage/arabian_c/bg.pck", "/stage/arabian_c", "bg", 7, 6300000, {
        {"i_sw_kurukuru", "tm2", 42080},
        {"sw_kuru2_base", "i3r prio=1000 start=0 end=780", 27003, "sw_hero_base"},
        {"sw_kuru2", "i3r prio=1000 start=0 end=780", 276729, "sw_hero_wheel"},
        {"sw_kuru2_base", "i3r prio=1000 start=0 end=780", 27003, "sw_hero_panel"},
        {"sw_kuru2", "i3m", 112, "sw_hero_base_off"},
        {"sw_kuru2", "i3m", 112, "sw_hero_wheel_on"},
        {"sw_kuru2", "i3m", 112, "sw_hero_wheel_off"},
    }
};

int wheel_ready(void)
{
    if (!wheel_owned() || (!is_borrowed(&hero_wheel) && !is_borrowed(&hero_crank))) return 0;
    s32 room = func_0036EED0();
    if (room < 1048576) {
        ae3_log("Skipping the hero wheel in tomo_a. Need 1048576 bytes free, have %d.", room);
        return 0;
    }
    return placed("sw_hero") && placed("ngp_prize") && model_exists("a_dummy1") &&
           model_exists("sw_hero_base") && model_exists("sw_hero_panel") && model_exists("sw_hero_wheel") &&
           wheel_motions();
}
int wheel_motions(void)
{
    return motion_exists("sw_hero_base_off") && motion_exists("sw_hero_wheel_on") && motion_exists("sw_hero_wheel_off");
}
int wheel_present(void) { return func_0020B130(key) != NULL; }

/* No script return value distinguishes failed creation of the light. Check
 * before native construction, where the target is still optional. */
AE3_WRAP(void *,func_00377AB0,(const char *settings))
{
    const char *required = same(settings,key) ? light : tunnel_light(settings);
    if (required && (!same(settings+0x40, required) || !func_0020B130(required))) {
        ae3_log("Leaving out the hero wheel without its light");
        return NULL;
    }
    return AE3_NEXT(func_00377AB0)(settings);
}

/* The Spark searches enemy aim targets. This switch only advertises a
 * trigger and a message pipe. On each actual burst (not its delayed damage
 * pass), also offer the local switch the player's hit. Its own onHit keeps
 * the action and half-second checks. No changes to regular targets. */
void wheel_spark(void)
{
    if (!enabled(&wheel) || !playable() || !wheel_owned() ||
        !same(func_00207F78(), wheel.area)) return;
    u8 *actor = func_00221644();
    u8 *target = func_0020B130(key);
    if (actor && target && *(s32 *)(target+0xe4) != 2 &&
        near((const f32 *)(actor+0x30), ((f32 *)(target+0x30))[0],
             ((f32 *)(target+0x30))[1], ((f32 *)(target+0x30))[2], 40)) /* look-wheel: 40, not 30. The laser before a slow Spark pushes the hero away */
        func_005DF9C8(target,actor);
}

/* look-wheel: is somebody in the hero's form within reach of a wheel that is off? Also of the two in the tunnel. */
static int at_wheel(void)
{
    static const _Alignas(16) char wheels[][32] = {"ngp_wheel_1", "ngp_tunnel_1", "ngp_tunnel_2"};
    if (*(s32 *)(D_00649910+12) != 6 || !playable()) return 0;
    const u8 *actor = func_00221644();
    for (unsigned i = 0; actor && i < COUNT(wheels); ++i) {
        const u8 *target = func_0020B130(wheels[i]);
        if (!target) continue;
        const f32 *at = (const f32 *)(target+0x30);
        if (*(const s32 *)(target+0xe4) != 2 && near((const f32 *)(actor+0x30), at[0], at[1], at[2], 40)) return 1;
    }
    return 0;
}

/* look-wheel: it still takes four bursts. But as long as somebody goes on trying, a wheel loses only a quarter from the second second
 * after a burst on. charge is its value before this step. */
void wheel_keeps(u8 *self, f32 charge)
{
    f32 *now = (f32 *)(self+0x10c);
    if (*(s32 *)(self+0xe4) == 1 && *now < charge && *(f32 *)(self+0x124) > 1 && at_wheel())
        *now = charge - (charge - *now)*0.25f;
}

/* look-wheel: the Spark wants a new quarter turn of the right stick every quarter of a second, and never sees one if the stick jumps
 * from side to side as four arrow keys do. That is quick for a thumb and very quick for a keyboard. Beside the wheel half a second is enough,
 * and a jump by a quarter counts if it goes on the same way round as the one before. */
struct Counter { void *methods; f32 value; s32 levels; const f32 *starts; f32 quiet; s32 pushes; f32 since, pause; s32 mode; };
AE3_WRAP(void, func_0035166C, (struct Counter *c)) /* StickCounter_update */
{
    static f32 x, z, rest;  /* where the stick pointed last, and for how long it has been let go */
    static s32 way;
    int helps = c->mode == 1 && c->levels == 3 && at_wheel();
    f32 normal = c->pause;
    if (helps) c->pause = 0.5f;
    s32 before = c->pushes;
    AE3_NEXT(func_0035166C)(c);
    if (!helps) { x = z = 0; way = 0; return; }
    c->pause = normal;
    const f32 *now = (const f32 *)(D_00649730+0x90);
    if (now[0] == 0 && now[2] == 0) {
        rest += D_00635488;
        if (rest > 0.25f) { x = z = 0; way = 0; }
        return;
    }
    rest = 0;
    f32 dot = x*now[0] + z*now[2], cross = x*now[2] - z*now[0];
    if ((x != 0 || z != 0) && dot < 0.2f && dot > -0.9f) {
        s32 turn = cross > 0 ? 1 : -1;
        if (turn == way && c->pushes == before) { ++c->pushes; c->since = 0; c->value = c->pushes; }
        way = turn;
    }
    x = now[0]; z = now[2];
}

void wheel_switched(const char *name)
{
    if (!same(name,key)) return;
    static const _Alignas(16) char box[32] = "ngp_prize", message[32] = "earned", empty[32] = "";
    static const _Alignas(16) char order[32] = "ngp_coins";
    if (func_0020B130(box) && func_0020B130(order) && grant_mark(REWARD_WHEEL,0)) {
        func_0037AC30(box,message,empty);
        ae3_log("Hero wheel: released ten singles");
    }
}

/* The substitute's axle runs along local Y at the origin. Rotate it upright
 * to face the approach from the city. Spin from the native panel angle.
 * Its second support is the illuminated cap, lifted while the wheel is on. */
extern f32 func_0036DA14(f32);
extern f32 func_0036DBF4(f32);
static void upright(u8 *model, const f32 *at, f32 height, f32 scale, f32 angle)
{
    f32 *position = (void *)(model+0x60), *q = position+4, *size = position+8;
    position[0] = at[0];
    position[1] = at[1]+height;
    position[2] = at[2];
    f32 s = 0.70710678f * func_0036DA14(angle*0.5f);
    f32 c = 0.70710678f * func_0036DBF4(angle*0.5f);
    q[0] = -s; q[1] = c; q[2] = c; q[3] = -s;
    size[0] = size[1] = size[2] = scale;
}
AE3_WRAP(void,func_005DF214,(u8 *self))
{
    if (is_borrowed(&hero_crank) && same((const char *)self+0x10,key)) {
        const f32 *at = (const void *)(self+0x30);
        upright(*(u8 **)(self+0xc0),at,14.05f,0.5f,0);
        upright(*(u8 **)(self+0xc4),at,14.05f,0.5f,*(f32 *)(self+0x110));
        upright(*(u8 **)(self+0xc8),at,27+8*(*(f32 *)(self+0x104)),0.20f,0);
    }
    AE3_NEXT(func_005DF214)(self);
}
