#include "charger.h"
#include "borrow.h"

static int resting, west;

static int wanted(const char *area)
{
    return is_here(&energy, area) || is_here(&energy_hong, area) || is_here(&energy_toy, area);
}

#define BASE "sw_kuru2_base"
#define MODEL "i3r prio=1000 start=0 end=780"
const struct Source charger_crank = {
    wanted, NULL, NULL, "/stage/arabian_c/bg.pck.sz", "/stage/arabian_c/bg.pck", "/stage/arabian_c", "bg", 16, 6650000, {
        {"i_sw_kurukuru", "tm2", 42080},
        {BASE, MODEL, 27003},
        {"sw_kuru2_base_col_base_kuru1", "i3c geom=sw_kuru2_base parent=sw_kuru2_base", 820},
        {BASE, "chb", 1232},
        {"sw_kuru2", MODEL, 276729},
        {"sw_kuru2_col_sw_kuru1", "i3c geom=sw_kuru2 parent=sw_kuru2", 3220},
        {"sw_kuru2", "chb", 580},
        {"sw_kuru2", "i3m", 112},
        {"sw_kuru2_sortOff__sw1_uv_0", "cts", 96},
        {"sw_kuru2_1_sortOff__sw1_uv_0", "cts", 96},
        {"sw_kuru2_base_sortOff__sw1_uv_0", "cts", 96},
        {"sw_kuru2_base_1_sortOff__sw1_uv_0", "cts", 96},
        {BASE, MODEL, 27003, "sw_akie_bottom"},
        {BASE, MODEL, 27003, "sw_akie_top"},
        /* The two frame transforms are set by hand at draw time. */
        {"sw_kuru2", "i3m", 112, "sw_akie_top"},
        {"sw_kuru2", "i3m", 112, "sw_akie_bottom"}
    }, .keep = 1
};

/* The phone asks while selecting packages, before the area's setup. */
int charger_present(void) { return is_borrowed(&charger_crank); }

int charger_ready(void)
{
    resting = 0;
    if (!charger_present()) return 0;
    west = same(func_00207F78(), energy_hong.area);
    if (func_0036EED0() >= 1572864 &&
        placed("ngp_handle") && placed("ngp_machine") &&
        model_exists("sw_kuru2") && model_exists(BASE) &&
        model_exists("sw_akie_bottom") && model_exists("sw_akie_top") &&
        motion_exists("sw_kuru2") && motion_exists("sw_akie_top") && motion_exists("sw_akie_bottom"))
        return 1;
    ae3_log("Aki's machine is left out: a part is missing, or %d bytes free in one piece are fewer than 1572864.", func_0036EED0());
    give_back(&charger_crank);
    return 0;
}

/* The crank's axle, not the feet of its support, is the model origin.
 * Apply the same scale to the drawing, the wheel and its sensors. */
AE3_WRAP(void, func_006085BC, (u8 *handle)) /* RollerHandleEntity_preDraw */
{
    if (charger_present() && same((char *)handle + 0x10, "ngp_crank")) {
        f32 *scale = (void *)(handle + 0x130);
        scale[0] = scale[1] = scale[2] = 0.5f;
    }
    AE3_NEXT(func_006085BC)(handle);
}

/* Looking at the wheel from behind the dispenser can put the whole
 * foreground panel in front of the lens. Hide the frame for that view.
 * Clip the eye-to-focus segment against the two bars, leaving the open
 * space above the wheel visible. No camera or collision data changes. */

static int cross_slab(f32 a, f32 b, f32 lo, f32 hi, f32 *enter, f32 *leave)
{
    if (a == b) return a >= lo && a <= hi;
    f32 start = ((a < b ? lo : hi) - a) / (b - a);
    f32 end = ((a < b ? hi : lo) - a) / (b - a);
    if (*enter < start) *enter = start;
    if (*leave > end) *leave = end;
    return *enter <= *leave;
}

static int blocks_view(const f32 *p)
{
    if (!D_0064943C || !*D_0064943C) return 0;
    const f32 *eye = (const void *)(*D_0064943C + 0xc0);
    const f32 *aim = eye + 4;
    /* energy-b: map the Hong Kong sightline back to the palace axes. */
    f32 local_eye[3], local_aim[3];
    if (west) {
        local_eye[0] = p[0] + (eye[2] - p[2]);
        local_eye[1] = eye[1];
        local_eye[2] = p[2] - (eye[0] - p[0]);
        local_aim[0] = p[0] + (aim[2] - p[2]);
        local_aim[1] = aim[1];
        local_aim[2] = p[2] - (aim[0] - p[0]);
        eye = local_eye;
        aim = local_aim;
    }
    f32 first = 0, last = 1;
    if (!cross_slab(eye[0], aim[0], p[0]-4, p[0]+4, &first, &last))
        return 0;
    f32 a = first, b = last;
    return (cross_slab(eye[2], aim[2], p[2]-4, p[2]+4, &a, &b) &&
            cross_slab(eye[1], aim[1], p[1], p[1]+38, &a, &b)) ||
           (cross_slab(eye[2], aim[2], p[2], p[2]+15, &first, &last) &&
            cross_slab(eye[1], aim[1], p[1]+9, p[1]+20, &first, &last));
}

extern s32 func_00267F8C(void *, const f32 *); /* Model_setMatrix */
AE3_WRAP(void, func_005FE1C4, (u8 *state)) /* State_energycharger_onPreDraw */
{
    AE3_NEXT(func_005FE1C4)(state);
    if (!charger_present()) return;
    const u8 *body = *(u8 **)(state + 0x14);
    if (!same((const char *)body + 0x10, "ngp_charger")) return;
    const f32 *p = (const f32 *)(body + 0x30);
    u8 *bottom = *(u8 **)(state + 0x44), *top = *(u8 **)(state + 0x48);
    if (blocks_view(p)) {
        top[0x30] = bottom[0x30] = 0;
        return;
    }
    /* energy-b: the upper and lower halves share the same orientation. */
    f32 x = west ? 0.48f : 0, z = west ? 0 : -0.48f;
    const _Alignas(16) f32 stand[16] = {
        x,0,z,0, z,0,-x,0, 0,0.48f,0,0, p[0],p[1]+13.5f,p[2],1
    };
    func_00267F8C(bottom, stand);
    /* The upper yellow pane extends in proportion to the native five-unit
     * gauge. During ejection (5..6) it returns to rest. */
    f32 time = *(const f32 *)(body + 0x650);
    f32 level = time <= 5 ? time * 0.2f : time < 6 ? 6 - time : 0;
    const _Alignas(16) f32 head[16] = {
        x,0,z,0, -z,0,x,0, 0,-0.48f - 0.27f * level,0,0, p[0],p[1]+15.6f,p[2],1
    };
    func_00267F8C(top, head);
}

/* The standard handle is geared for a bridge. At its speed cap the native
 * trigger takes 16 blows at the speed cap. Gear only this receiver up.
 * Leave the crank's angle, hit detection, click thresholds and decay intact. */
AE3_WRAP(void, func_005FDE74, (u8 *state)) /* State_watching_trigger_onUpdate */
{
    if (!charger_present()) {
        AE3_NEXT(func_005FDE74)(state);
        return;
    }
    u8 *machine = *(u8 **)(state + 0x14);
    u8 *body = *(u8 **)(machine + 0x14);
    if (!same((char *)body + 0x10, "ngp_charger")) {
        AE3_NEXT(func_005FDE74)(state);
        return;
    }
    u8 *handle = func_0020B130(body + 0x180);
    if (!handle) return;
    f32 *trigger = (f32 *)(handle + 0x6c);
    f32 original = *trigger;
    f32 adjusted = original * 3.1f;
    resting = adjusted >= 1;
    *trigger = resting ? 1 : adjusted;
    AE3_NEXT(func_005FDE74)(state);
    *trigger = original;
}

/* During the built-in cooldown the wheel winds down. The retail roller
 * still accepts blows after the charger's nonactive message. */
AE3_WRAP(s32, func_00608478, (u8 *handle, void *actor, s32 shape, void *hit)) /* RollerHandleEntity_onHit */
{
    if (charger_present() && resting && same((char *)handle + 0x10, "ngp_crank"))
        return 0;
    return AE3_NEXT(func_00608478)(handle, actor, shape, hit);
}
