#include "rest.h"

/* All hooks run on the game thread. These are byte offsets in the game's objects. */
#define FIELD(object, offset, type) (*(type *)((u8 *)(object) + (offset)))
static int second, robots;

/* Adding a hundred PAL steps in single precision falls just short of two. */
static int two_seconds(f32 elapsed)
{
    return elapsed >= 2.0f - 0.00001f;
}

/* Mesal Gear. A successful read always goes through Pad_readButtons, even
 * if no button is down. Don't poll the hardware a second time. */
extern u8 *D_00649728; /* padManager */
static int connected;
static u8 *waiting;
static s32 chosen;
static f32 wait_time;

AE3_WRAP(void, func_0051785C, (u8 *pad, void *vibration, void *recording)) /* Pad_update */
{
    if (second && D_00649728 && pad == D_00649728 + 0x1C)
        connected = 0;
    AE3_NEXT(func_0051785C)(pad, vibration, recording);
}

AE3_WRAP(void, func_005179B0, (u8 *pad, void *data)) /* Pad_readButtons */
{
    AE3_NEXT(func_005179B0)(pad, data);
    if (second && D_00649728 && pad == D_00649728 + 0x1C)
        connected = 1;
}

#define METAL_STATE(body) FIELD(body, 0x288, s32)

AE3_WRAP(s32, func_002C7BE8, (u8 *body)) /* MGSMetalBody_startChosenAttack */
{
    /* Let the boss choose and reset its own timers. The drill, a skipped turn
     * and the end of the fight must never become a request for a button. */
    int offer = second && connected && D_00649728 && METAL_STATE(body) == 4;
    s32 changed = AE3_NEXT(func_002C7BE8)(body);
    if (offer && changed) {
        switch (METAL_STATE(body)) {
        case 6: case 9: case 12: case 14: case 17: case 20: case 23: case 26: case 29:
            waiting = body;
            chosen = METAL_STATE(body);
            wait_time = 0;
            METAL_STATE(body) = 5;
            break;
        }
    }
    return changed;
}

AE3_WRAP(void, func_002C8774, (u8 *body)) /* MGSMetalBody_stateChooseByButton */
{
    if (!second || body != waiting) {
        AE3_NEXT(func_002C8774)(body);
        return;
    }
    wait_time += D_00635488;
    if (!connected || !D_00649728 || two_seconds(wait_time)) {
        FIELD(body, 0x23C, f32) = 0;
        METAL_STATE(body) = chosen;
    } else {
        AE3_NEXT(func_002C8774)(body);
    }
    if (METAL_STATE(body) != 5)
        waiting = 0;
}

struct Clip {
    const char *motion, *options;
};
struct Sequences {
    u8 gap[0x10];
    char name[32];
    const struct Clip *clips;
    const char **labels;
    const struct Clip **starts;
    s32 count;
};
struct Actor {
    u8 gap[0x18];
    struct Sequences *sequences;
};
struct Owner {
    u8 gap[8];
    struct Actor *actor;
};
struct Listener {
    void *methods;
    struct Owner *owner;
};
_Static_assert(__builtin_offsetof(struct Sequences, starts) == 0x38 &&
               __builtin_offsetof(struct Actor, sequences) == 0x18 &&
               __builtin_offsetof(struct Listener, owner) == 4, "robot animation tables");

/* The library compares whole 32-byte keys, including the zero padding. A
 * single clip begins and ends its sequence and sends ONESHOT on completion.
 * GroundBehavior_enterProvoke sets the follow-up to event 11 (idle). */
struct Gesture {
    const char *table;
    _Alignas(16) const char motion[32];
    struct Clip clip;
    int reported;
};
static struct Gesture gestures[] = {
    {"anim_zak_dro", "zak_dro_chou", {0}, 0},
    {"anim_zak_gnd_aku", "zak_gnd_aku_chou_o", {0}, 0},
    {"anim_zak_gnd_arb", "zak_gnd_arb_chou_o", {0}, 0},
    {"anim_zak_gnd_chi", "zak_gnd_chi_chou_o", {0}, 0},
    {"anim_zak_gnd_gnm", "zak_gnd_gnm_chou", {0}, 0},
    {"anim_zak_gnd_knt", "zak_gnd_knt_chou_o", {0}, 0},
    {"anim_zak_gnd_nin", "zak_gnd_nin_chou_o", {0}, 0},
    {"anim_zak_gnd_nrm", "zak_gnd_nrm_chou2_o", {0}, 0},
    {"anim_zak_gnd_sht2", "zak_gnd_sht2_chou_o", {0}, 0},
};

enum { PROVOKE = 22 };

static const struct Clip *gesture(struct Sequences *set)
{
    if (!set || !set->starts || set->count <= PROVOKE || set->count > 32 ||
        !set->labels || !set->labels[PROVOKE] || !same(set->labels[PROVOKE], "PROVOKE"))
        return 0;

    /* The placed shooter in asia_d and toyhouse_d uses the third table
     * with the second model. Match its idle clip before borrowing that row. */
    const char *table = set->name;
    if (same(table, "anim_zak_gnd_sht3")) {
        const struct Clip *idle = set->starts[2];
        if (!idle || !idle->motion || !same(idle->motion, "zak_gnd_sht2_std_o"))
            return 0;
        table = "anim_zak_gnd_sht2";
    }

    /* The second shooter inherits the first one's row before its own table
     * is applied. Keep every other existing row, including other mods'. */
    const struct Clip *old = set->starts[PROVOKE];
    if (old && (!same(set->name, "anim_zak_gnd_sht2") || !old->motion || !same(old->motion, "zak_gnd_sht_chou_o")))
        return 0;

    for (u32 i = 0; i < COUNT(gestures); ++i) {
        struct Gesture *g = &gestures[i];
        if (!same(table, g->table))
            continue;
        void *motions = func_0025F0CC();
        if (motions && func_0025F14C(motions, g->motion) >= 0) {
            g->clip.motion = g->motion;
            g->clip.options = "beslONESHOT:";
            return &g->clip;
        }
        if (!g->reported) {
            ae3_log("No %s in this area. Kept the usual movement.", g->motion);
            g->reported = 1;
        }
        break;
    }
    return 0;
}

AE3_WRAP(s32, func_00173AFC, (struct Listener *listener, void *walls, void *point, s32 unused, u32 mask)) /* GroundWallListener_onWalls */
{
    /* The wall test and the synchronous entry into Provoke both consult
     * slot 22. The puppet keeps the clip, so only lend the table the row
     * for this call. Never carry a motion from one area into another. */
    struct Sequences *set = robots && listener->owner && listener->owner->actor ? listener->owner->actor->sequences : 0;
    const struct Clip *clip = gesture(set);
    if (!clip)
        return AE3_NEXT(func_00173AFC)(listener, walls, point, unused, mask);

    const struct Clip *saved = set->starts[PROVOKE];
    set->starts[PROVOKE] = clip;
    s32 result = AE3_NEXT(func_00173AFC)(listener, walls, point, unused, mask);
    set->starts[PROVOKE] = saved;
    return result;
}

/* The thief has a different wall listener. Let it finish the dash and
 * play its stop signal. Only a successful theft can lead to collection.
 * That state runs on a three-second timer, independent of the animation. */
static u8 *blocked_thief;
static f32 blocked_time;

AE3_WRAP(s32, func_00193B00, (u8 *thief, void *state)) /* enemy_Thief_update */
{
    if (blocked_thief && blocked_thief == thief) {
        blocked_time += D_00635488;
        if (two_seconds(blocked_time))
            blocked_thief = 0;
    }
    return AE3_NEXT(func_00193B00)(thief, state);
}

AE3_WRAP(void, func_001917A8, (u8 *listener, void *wall, s32 unused, s32 edge)) /* ThiefWallListener_onBlocked */
{
    AE3_NEXT(func_001917A8)(listener, wall, unused, edge);
    if (robots) {
        /* The listener is embedded at +410. Its link points at the state
         * machine, which begins 16 bytes before the thief itself. */
        blocked_thief = listener - 0x410;
        blocked_time = 0;
    }
}

AE3_WRAP(s32, func_00192C9C, (u8 *thief)) /* enemy_Thief_enterCollection */
{
    if (!robots || blocked_thief != thief)
        return AE3_NEXT(func_00192C9C)(thief);
    blocked_thief = 0;

    struct Sequences *set = FIELD(thief, 0xA0, struct Sequences *);
    const struct Clip *clip = gesture(set);
    if (!clip || !same(set->name, "anim_zak_dro"))
        return AE3_NEXT(func_00192C9C)(thief);

    /* Play just once, then fall through to the thief's own running loop.
     * No ONESHOT, no changes to the mover, timer or collision handling. */
    enum { RUN = 4 };
    const struct Clip *saved = set->starts[RUN];
    if (!saved || !saved->motion || !same(saved->motion, "zak_dro_dush1A") ||
        !saved->options || !same(saved->options, "RUN:bjbRUN"))
        return AE3_NEXT(func_00192C9C)(thief);

    static struct Clip clips[2];
    clips[0] = (struct Clip){clip->motion, "b"};
    clips[1] = *saved;
    set->starts[RUN] = clips;
    s32 result = AE3_NEXT(func_00192C9C)(thief);
    set->starts[RUN] = saved;
    return result;
}

void rest_fights_begin(const char *name)
{
    /* Recheck the story on each visit, including the move to the mini game.
     * No choice or pending gesture can outlive its area. */
    robots = fights_enabled();
    second = same(name, "mgs5_b") && ae3_setting("second_pad") && our_story();
    connected = 0;
    waiting = NULL;
    blocked_thief = NULL;
}
