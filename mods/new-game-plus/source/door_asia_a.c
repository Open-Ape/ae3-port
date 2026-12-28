#include "village.h"

/* The character's collision volume reaches past the edge of the deck.
 * Require the centre too. Nothing on the deck itself can trip the door. */
static int seen_far, hut_broken;

/* The raft comes up as soon as it can be used, and then it stays for the rest of the visit. As long as a hero would only fall through it,
 * nobody sees it. */
enum { UNKNOWN, BELOW, RISING, AFLOAT };
static int raft;
static int raft_works(void) { return D_00649910[0xcc+203] || hut_broken || visited(&palace); }

static void raft_step(void)
{
    static const _Alignas(16) char name[32]="ngp_float", hide[32]="disp_off", show[32]="disp_on", none[32]="",
                                   splash[32]="COM2_Water_JumpOut";
    static f32 home;
    u8 *self=func_0020B150(name);
    if (!self) return;
    f32 *y=(f32 *)(self+0x664);         /* RangeSwitchEntity.transform.position */
    if (raft == UNKNOWN) {
        raft = raft_works() ? AFLOAT : BELOW;
        if (raft == AFLOAT) return;
        home=*y;
        *y=home-16;
        func_0037AC30(name, hide, none);
    } else if (raft == BELOW && raft_works()) {
        raft=RISING;
        func_0037AC30(name, show, none);
        func_00362178(splash);
        ae3_log("The raft comes up.");
    } else if (raft == RISING) {
        *y += ((home-*y)*4+2)*D_00635488;
        if (*y >= home) {
            *y=home;
            raft=AFLOAT;
        }
    }
}

static const f32 *centre(void)
{
    static const _Alignas(16) char hero[32]="player";
    const u8 *player=func_0020B150(hero);
    return player ? (const f32 *)(player+0x30) : NULL;
}

AE3_WRAP(void, func_005CEAF0, (u8 *door)) /* ChangeAreaEntity_update */
{
    AE3_NEXT(func_005CEAF0)(door);
    if (!same((const char *)door+0x10, "ngp_sail")) return;
    const f32 *pos=centre();
    if (pos && !seen_far) {
        f32 dx=pos[0]+125, dz=pos[2]-1090;
        seen_far=dx*dx+dz*dz >= 40*40;
    }
    if (!hut_broken) {
        static const _Alignas(16) char wall[32]="toire2_asi_a";
        const u8 *b=func_0020B150(wall);
        if (b && b[0x88]) hut_broken=1; /* BreakableEntity.trigger.on */
    }
    raft_step();
}

/* A runner can overshoot at deck height. Wait until the hero comes down within two units of the raft or swims to it. See hooks.c. */
int raft_waits(const u8 *door)
{
    if (!same((const char *)door+0x10, "ngp_sail")) return 0;
    const f32 *pos=centre();
    return !seen_far || !raft_works() ||
           !pos || pos[1] > 4 || pos[0] < -145 || pos[0] > -105 ||
           pos[2] < 1070 || pos[2] > 1110;
}

static const struct Point landing[] = {
    {.name="player_from_c", .x=-220, .y=14, .z=1090, .rotation={0,.707107f,0,.707107f}},
    /* The unanimated I3D bind pose is centred on (201.026,-.011,929.234).
     * Cancel the offset in this instance only. Do not move the original mesh. */
    {.name="ngp_raft_a", .x=-326.026f, .y=2.011f, .z=160.766f, .width=1,.height=1,.depth=1},
    {.name="ngp_AtoC", .x=-125, .y=5, .z=1090, .shape=1, .width=40, .height=30, .depth=40},
    {0}
};

static int landing_ready(void)
{
    seen_far=hut_broken=raft=0;
    return placed("ngp_AtoC") && placed("player_from_c") && placed("ngp_raft_a") &&
           model_exists("asi_a_ikada01") && func_0036EEBC() >= 512000;
}

const struct Door asia_raft = {
    .place=&palace, .area="asia_a",
    .points=landing, .prepare=landing_ready,
    .after="new_ent('RangeSwitch',{name='ngp_float',tag_name='ngp_raft_a',model_name='asi_a_ikada01'})\n"
           "new_ent('ChangeArea',{name='ngp_sail',box_name='ngp_AtoC',next_area_name='asia_c',next_spawn_name='player_raft'})"
};
