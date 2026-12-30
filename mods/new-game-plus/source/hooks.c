/* Functions of the game that more than one piece goes around. The kit takes each of them once in a mod. So they stand here, and
 * what a piece does in them stands in its own file. */
#include "ground.h"
#include "scene.h"
#include "tunnel.h"
#include "guests_west.h"
#include "rider_tomo_d.h"

void sand_before(struct Ape *);                  /* sand_asia_c.c */
void sand_after(struct Ape *);
AE3_WRAP(void, func_003108D4, (struct Ape *body)) /* monkeyBody_update */
{
    if (body->row && body->row->number == rider[0].number) rider_face(body);
    sand_before(body);
    AE3_NEXT(func_003108D4)(body);
    sand_after(body);
}

void wheel_spark(void);                         /* wheel.c */
AE3_WRAP(void, func_005884B4, (u8 *spark, s32 strength, u8 damage)) /* HeroSpark::strike */
{
    AE3_NEXT(func_005884B4)(spark, strength, damage);
    if (!damage) {
        wheel_spark();
        tunnel_spark();
    }
}

void wheel_switched(const char *name);            /* wheel.c */
void wheel_keeps(u8 *self, f32 charge);           /* look-wheel: wheel.c */
AE3_WRAP(void, func_005DF4E8, (u8 *self)) /* HeroSwitchEntity_update */
{
    s32 previous = *(s32 *)(self + 0xe4);
    f32 charge = *(f32 *)(self + 0x10c);
    AE3_NEXT(func_005DF4E8)(self);
    wheel_keeps(self, charge);
    if (previous != 2 && *(s32 *)(self + 0xe4) == 2) {
        const char *name = (const char *)self + 0x10;
        wheel_switched(name);
        tunnel_switched(name);
    }
}

const void *village_actions(const void *file);    /* place_asia_c.c */
AE3_WRAP(void, func_00558B2C, (void *set, const void *file)) /* ActionSequences_read */
{
    AE3_NEXT(func_00558B2C)(set, tunnel_actions(village_actions(file)));
}

void ball_steps(void *table);                 /* place_castle_c.c */
void *icebox_steps(void *table);              /* place_iceland_d.c */
AE3_WRAP(void, func_0030C798, (void *self, void *table)) /* ActionSequences_construct: the steps of the monkeys of an area */
{
    ball_steps(table);
    AE3_NEXT(func_0030C798)(self, icebox_steps(table));
}

void home_texts(const char *area);            /* home_aki.c */
void twins_texts(const char *area);           /* door_travel_a.c */
void calls_open(const char *area);            /* calls.c */
void calls_close(void);
void home_close(void);
extern s32 func_00236508(void);                 /* presentStage_countMonkeysToCatch */
extern void func_0029169C(s32, s32);           /* StatusValues_setMonkeys */
void refresh_free_play_count(void)
{
    if (func_00236634() != 4) return;
    s32 left = func_00236508();
    u8 *status = func_0029157C();
    if (status[1] != left) func_0029169C((s32)status, left);
}

void crew_area(const char *area);             /* crew_space_c.c */
AE3_WRAP(void, func_001F2138, (const char *area)) /* stageText_load: the last step before an area is played */
{
    AE3_NEXT(func_001F2138)(area);
    if (playable()) {
        EACH_DOOR(i) {
            const struct Door *d = *i;
            if (!d->redirect[0] || !door_here(d, area)) continue;
            const u8 *exit = func_0020B150(d->redirect);
            if (!exit || !same((const char *)exit + 0x110, d->place->area)) {
                ae3_log("Door %s in %s was not redirected.", d->redirect, area);
                if (func_00236634() == 4) area_part_failed(d->place);
            }
        }
        /* Free Play cached its total before the entrance scripts ran. */
        refresh_free_play_count();
    }
    crew_area(area);
    home_texts(area);
    twins_texts(area);
    calls_open(area);
}
AE3_WRAP(void, func_001F23D4, (void)) /* stageText_remove */
{
    calls_close();
    home_close();
    twins_texts(NULL);
    home_texts(NULL);
    AE3_NEXT(func_001F23D4)();
}

/* Both stage handlers can advance the race clock. On PAL the runtime
 * writes its tick outside the 0022E20C chain, even on fields that skip
 * the save clock. Let the entire handler finish before undoing one
 * race tick. A reset or a pause leaves nothing to undo. */
extern s32 D_00647CA8;
int raft_holds_time(void);                    /* door_asia_a.c */
static s32 race_tick(void)
{
    return raft_holds_time() ? D_00647CA8 : -1;
}

static void restore_race_tick(s32 tick)
{
    if (tick >= 0 && D_00647CA8 == tick + 1)
        D_00647CA8 = tick;
}

int home_page(void);                          /* home_aki.c */
AE3_WRAP(void *, func_004D6320, (void *play)) /* StagePlaying_update */
{
    if (home_page())
        return NULL;
    show_return();
    EACH_PLACE(p)
        if ((*p)->step) (*p)->step();
    s32 tick = race_tick();
    void *next = AE3_NEXT(func_004D6320)(play);
    restore_race_tick(tick);
    return next;
}

AE3_WRAP(s32, func_004D6A7C, (void *play)) /* stage camera motion */
{
    s32 tick = race_tick();
    s32 next = AE3_NEXT(func_004D6A7C)(play);
    restore_race_tick(tick);
    return next;
}

/* After every death, before the area is built again. It fills the energy and takes a life: whoever asks whether it was the last one asks before. */
AE3_WRAP(void, func_004D6F84, (void *death))  /* StageDeath_chooseField */
{
    int last = (u8)func_004D6EEC() != 0;
    EACH_PLACE(p)
        if ((*p)->death) (*p)->death(last, death);
    AE3_NEXT(func_004D6F84)(death);
}

struct Breakable;
void snowhut_step(struct Breakable *self);    /* place_snowfesta_c.c */
void hut_step(u8 *self);                      /* hut_asia_c.c */
AE3_WRAP(void, func_005C138C, (struct Breakable *self)) /* BreakableEntity_update */
{
    snowhut_step(self);
    AE3_NEXT(func_005C138C)(self);
    hut_step((u8 *)self);
}

int raft_waits(const u8 *door);               /* door_asia_a.c */
int tank_exit_waits(const u8 *door, s32 shape); /* gate_snowfesta_d.c */
AE3_WRAP(void, func_005CE520, (u8 *door, void *actor, s32 other, s32 shape)) /* somebody touches the way to another area */
{
    if (!raft_waits(door) && !tank_exit_waits(door, shape))
        AE3_NEXT(func_005CE520)(door, actor, other, shape);
}

/* During a call the hero still takes his last step, and that can end in a door, which then broke the call off: in Europe the one before
 * the hall was never heard. A door asks again in each step, so it only has to wait. */
int call_is_on(void);                         /* calls.c */
AE3_WRAP(void, func_002082CC, (const char *area, const char *start)) /* stageCommand_changeArea */
{
    if (call_is_on())
        return;
    if (our_story() && (same(area, tunnel.area) || same(func_00207F78(), tunnel.area)))
        ae3_log("Tunnel: %s to %s at %s, mode %d.", func_00207F78(), area, start, func_00236634());
    remember_return(area, start);
    EACH_PLACE(p)
        if ((*p)->leaves) (*p)->leaves(area, start);
    AE3_NEXT(func_002082CC)(area, start);
}

struct Normal; struct DeckNormal;
static const struct Normal *rider_calm;
int rider_interrupted(struct Ape *ape)
{
    return !rider_calm || rider_calm->body != ape || rider_calm->hit || func_00317714(ape);
}

int west_calm(struct Normal *p, s32 stop);        /* guests_west.c */
int captain_calm(struct DeckNormal *p, s32 stop); /* place_arabian_d.c */
AE3_WRAP(s32, func_0055BBE0, (void *process, s32 stop)) /* monkey_NormalProcess_beCalm: what a monkey does as long as nothing disturbs it */
{
    if (west_calm(process, stop) || captain_calm(process, stop))
        return 0;
    const struct Normal *normal = process;
    if (!normal->body->row || normal->body->row->number != rider[0].number || !rider_ready())
        return AE3_NEXT(func_0055BBE0)(process, stop);
    const struct Normal *parent = rider_calm;
    rider_calm = normal;
    s32 result = AE3_NEXT(func_0055BBE0)(process, stop);
    rider_calm = parent;
    return result;
}
