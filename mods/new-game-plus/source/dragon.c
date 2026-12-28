#include "rest.h"

#define FIELD(object, offset, type) (*(type *)((u8 *)(object) + (offset)))
static int fight;                      /* he is here, and the tick is on */

struct OtherHalf {
    u8 gap[0xE0];
    void *model;
};

struct Dragon {
    u8 gap[0x58];
    s32 state, previous, step;
    u8 gap64[0x7C];
    void *model;
    u8 gapE4[0xC8];
    struct OtherHalf *ufo;
    u8 gap1B0[0x21E0];
    f32 energy, base, maximum;
};

extern void func_001043E8(struct Dragon *boss, s32 state, u8 reset); /* boss_bossBase_setState */
extern s32 func_0010ECFC(void *model, const char *name); /* boss_Puppet_findMotion */
extern void func_0010BC58(void); /* boss_releasePlayer */

enum { WAIT = 2, FELL = 8, SMALL = 10, BIG = 11, COUNTER = 12 };
static struct Reaction {
    struct Dragon *owner;
    int pending, active, held, done;
    u32 missing;
    f32 since_hit, elapsed;
} reaction;
static int responses;

static int has_motion(struct Dragon *boss, const char *name)
{
    return boss->model && boss->ufo && boss->ufo->model &&
           func_0010ECFC(boss->model, name) >= 0 && func_0010ECFC(boss->ufo->model, name) >= 0;
}

static void begin_reaction(struct Dragon *boss)
{
    int move = reaction.pending;
    reaction.pending = 0;
    if (boss->energy <= 0 || !func_00221644() || !func_00108AB8())
        return;
    if (++responses == 3) {
        responses = 0;
        move = COUNTER;
    } else if (move == FELL) {
        /* Damage0 already answered the key hit. It counts for the sneeze. */
        return;
    }
    const char *motion = move == COUNTER ? "Kushami" : move == BIG ? "Damage1" : "Damage3";
    if (!has_motion(boss, motion) || (move == COUNTER && !has_motion(boss, "Taiki"))) {
        if (!(reaction.missing & (1u << move))) {
            ae3_log("The dragon cannot finish %s here. Kept its usual move.", motion);
            reaction.missing |= 1u << move;
        }
        return;
    }
    reaction.active = move;
    reaction.done = 1;
    reaction.elapsed = 0;
    func_001043E8(boss, move, 1);
}

static void end_reaction(void)
{
    if (reaction.held && func_00221644())
        func_0010BC58();
    reaction.active = reaction.held = 0;
}

AE3_WRAP(s32, func_00488E44, (struct Dragon *boss, void *source, s32 shape, const u8 *hit)) /* boss_Dragon_onHit */
{
    if (!fight)
        return AE3_NEXT(func_00488E44)(boss, source, shape, hit);

    /* Leave damage, hit history, closing the keys and the death sequence to
     * the game. A hit can count without taking any more energy this frame. */
    f32 before = boss->energy;
    s32 result = AE3_NEXT(func_00488E44)(boss, source, shape, hit);
    if (result == 1 && hit && boss->energy > 0 && boss->energy < before &&
        ((boss->state >= WAIT && boss->state <= 6) || boss->state == FELL || boss->state == 14)) {
        /* The dragon is rebuilt during the fight. Its hit points carry
         * over, but a new puppet must not inherit a hold or a pending hit. */
        if (reaction.owner != boss)
            reaction = (struct Reaction){.owner = boss};
        if (before == boss->maximum)
            responses = 0;

        /* Use the damage flash threshold. Upgrade a burst for a heavier blow. */
        if (boss->state == FELL)
            reaction.pending = FELL;
        else if (FIELD(hit, 0x20, const f32) >= 10.0f)
            reaction.pending = BIG;
        else if (!reaction.pending)
            reaction.pending = SMALL;
        reaction.since_hit = 0;
    }
    return result;
}

AE3_WRAP(void, func_00489304, (struct Dragon *boss)) /* boss_Dragon_doUpdate */
{
    if (!fight || reaction.owner != boss) {
        AE3_NEXT(func_00489304)(boss);
        return;
    }

    if (reaction.pending) reaction.since_hit += D_00635488;
    if (reaction.active) reaction.elapsed += D_00635488;

    /* The counter holds the player for one update. A killing blow between
     * steps 2 and 3 can bypass its release. Never replace the new state. */
    if (reaction.active && boss->state != reaction.active)
        end_reaction();
    if (boss->state < WAIT || boss->state == 9 || boss->state == 13 || boss->state >= 15)
        reaction.pending = 0;

    /* He flinches only in the moment in which his next round would begin, and only from a blow that has just landed. Then the round
     * runs in full: stamp, knights, rocks, attack. So there is never more than one of these for one round, and it costs him no
     * attack. State 7 waits for a motion nobody starts. Only use self-starting states. */
    if (boss->state != WAIT && boss->state != reaction.active)
        reaction.done = 0;
    if (boss->state == WAIT && reaction.pending) {
        if (boss->step == 0 && !reaction.done && reaction.since_hit < 5.0f)
            begin_reaction(boss);
        reaction.pending = 0;
    }
    if (reaction.active && reaction.elapsed >= 10.0f) {
        end_reaction();
        func_001043E8(boss, WAIT, 1);
        ae3_log("The dragon's motion did not finish. Resumed the fight.");
    }

    AE3_NEXT(func_00489304)(boss);
    /* 10 and 11 end with the choice of an attack. The round that was put off comes first. */
    if ((reaction.active == SMALL || reaction.active == BIG) && (boss->state == 3 || boss->state == 4 || boss->state == 14))
        func_001043E8(boss, WAIT, 1);
    reaction.held = reaction.active == COUNTER && boss->state == COUNTER && boss->step == 3;
}

AE3_ON(area, (const char *name))
{
    reaction = (struct Reaction){0};
    responses = 0;
    rest_fights_begin(name);
    fight = same(name, "boss1_a") && fights_enabled();
}
