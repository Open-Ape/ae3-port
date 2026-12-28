/* The falling floor of the robot hall. The attack is the makers' own: their motion ATTACK_SP, their signal "Floor" and
 * their grid of plates are complete in the game, but nothing calls them. This file starts the motion now and then, hands
 * the 63 plates of place_space_c.c to the grid and switches a plate's collision with its motion. */
#include "ground.h"

enum { columns = 9, rows = 7, plate_count = columns * rows };
enum { resting, falling, returning };             /* the states of the makers' grid */

struct Clips { u8 other[0x38]; void **entries; s32 count; };
struct Model {
    u8 other[0x30];
    u8 shown, other31[0x80 - 0x31];
    f32 position[4];
    u8 other90[0xFC - 0x90];
    void *animator;
};
struct Plate {                                    /* CollidableEntity */
    u8 other[0x60];
    f32 position[4];
    u8 other70[0x1A0 - 0x70];
    struct Model *model;
    u8 other1A4[0x26C - 0x1A4];
    u8 collides;
};
struct Grid {
    struct Model **models;
    f32 *delays;
    s32 rows, columns;
    void *body;
    s32 state;
    f32 time;
};
/* enemy::MonkeyRobot. Its signal handler sees the same object from 0x10 further down. */
struct Robot {
    u8 other[0x38];
    void *body;
    u8 other3C[0xB0 - 0x3C];
    struct Clips *clips;
    u8 otherB4[0x660 - 0xB4];
    void *clip;                                   /* the first motion of the state that begins */
    s32 clip_time;
    u8 clip_flag, other669, clip_is_sequence, other66B[0x680 - 0x66B];
    u8 motion[0x7BC - 0x680];
    f32 health;
    u8 other7C0[0x8C0 - 0x7C0];
    char floor_model[32];                         /* "a_spc_c_panel", from the line FLOOR_MODEL */
    s32 own_plates;                               /* plates that the robot made itself. Its preDraw walks two lists with it */
    u8 other8E4[0x1AA0 - 0x8E4];
    struct Grid grid;
};
_Static_assert(__builtin_offsetof(struct Robot, health) == 0x7BC && __builtin_offsetof(struct Robot, own_plates) == 0x8E0 &&
               __builtin_offsetof(struct Robot, grid) == 0x1AA0 && __builtin_offsetof(struct Plate, collides) == 0x26C, "layout");

extern s32 func_0018B5E8(void *, s32);            /* enemy_ActionMachine_dispatch */

extern f32 func_0023CAC8(void *, s32);            /* Animator_getTime */
extern void func_0023C898(void *, f32);           /* Animator_setFirstTime */
extern void func_0023CB54(void *);                 /* Animator_clearMotions */
extern void func_001ACE0C(struct Grid *, struct Model **, f32 *, s32, s32, void *); /* FloorGrid_initialize */

extern const struct Place hall;

static struct Robot *robot;                       /* the one of the hall, from his waking up to his end */
static int blows = -1;                                 /* heavy ones since the last attack, or -1 before the first */
static struct Plate *plates[plate_count];
static struct Model *models[plate_count];
static f32 delays[plate_count];
static f32 homes[plate_count][3];

static int in_hall(void) { return in_play(&hall); }

/* All or nothing: without one of the plates, or without their motion, he fights as in the finished game. */
static void take_floor(void)
{
    _Alignas(16) char motion[32] = "a_spc_c_panel1_fall1";
    if (!same(robot->floor_model, "a_spc_c_panel") || func_0025F14C(func_0025F0CC(), motion) < 0) {
        ae3_log("The plates have no motion. The floor stays.");
        return;
    }
    for (int i = 0; i < plate_count; ++i) {
        _Alignas(16) char name[32] = "panel_A1";
        name[6] += i % columns;
        name[7] += i / columns;
        struct Plate *p = plates[i] = func_0020B130(name);
        if (!p || !(models[i] = p->model) || !p->model->animator) {
            ae3_log("There is no plate %s. The floor stays.", name);
            return;
        }
        for (int j = 0; j < 3; ++j)
            homes[i][j] = p->position[j];
    }
    func_001ACE0C(&robot->grid, models, delays, rows, columns, robot->body);
}

/* look-floor: hall_step already restores the enemy's health before he wakes.
 * Carry the heavy-blow count over the same visit, even after a fall or death.
 * Pointers to the old plates never cross an area rebuild. */
void floor_begin(void)
{
    blows = -1;
}

AE3_WRAP(void, func_001A7678, (struct Robot *self)) /* enemy_MonkeyRobot_destruct */
{
    robot = NULL;
    AE3_NEXT(func_001A7678)(self);
}

/* He wakes up once in each building of the area, when the hero comes near or strikes him. */
AE3_WRAP(s32, func_001AA040, (struct Robot *self, s32 event)) /* enemy_MonkeyRobot_enterBoot */
{
    s32 result = AE3_NEXT(func_001AA040)(self, event);
    if (!in_hall())
        return result;
    robot = self;
    take_floor();
    return result;
}
AE3_WRAP(s32, func_001A9038, (void *hits)) /* enemy_MonkeyRobotHitLevel_enterKnockedDown */
{
    if (robot && blows >= 0)
        ++blows;
    return AE3_NEXT(func_001A9038)(hits);
}

/* Behind a heavy blow the finished game always plays the motion of his anger. Now ATTACK_SP comes in its place, with
 * the first of these blows that leaves him less than 130 points and with every second one behind it. */
AE3_WRAP(s32, func_001AAC60, (struct Robot *self)) /* enemy_MonkeyRobot_enterAnger */
{
    enum { attack = 8 };
    s32 result = AE3_NEXT(func_001AAC60)(self);
    if (self != robot || !robot->grid.models || robot->grid.state != resting || robot->health <= 0 ||
        (blows < 0 ? robot->health >= 130 : blows < 2) || robot->clips->count <= attack || !robot->clips->entries[attack])
        return result;
    blows = 0;
    robot->clip = robot->clips->entries[attack];
    robot->clip_time = 0;
    robot->clip_flag = 0;
    robot->clip_is_sequence = 1;
    func_0018B5E8(robot->motion, 1);              /* cancels, then begins */
    func_0018B5E8(robot->motion, 3);
    return result;
}

/* His motion waits in the air until the grid releases it. The handler starts the grid only for a robot with plates of
 * its own. It gets the number for this one call, because the drawing would look for lists that are not there. */
AE3_WRAP(void, func_001A90D4, (void **self, s32 kind, s32 count, const char **words)) /* enemy_MonkeyRobotCommands_onSignal */
{
    int floor = robot && (u8 *)self[1] + 0x10 == (u8 *)robot && robot->grid.models && robot->grid.state == resting &&
                count > 0 && same(words[0], "Floor");
    if (floor)
        robot->own_plates = plate_count;
    AE3_NEXT(func_001A90D4)(self, kind, count, words);
    if (floor)
        robot->own_plates = 0;
}

/* The final punch can leave the rider over a moving column. Restore
 * the whole landing at once, before the next collision step. Waiting
 * even one second here lost the winner a biscuit at 50 Hz. */
AE3_WRAP(s32, func_001AB340, (struct Robot *self)) /* enemy_MonkeyRobot_enterDestruction */
{
    if (self == robot && self->grid.models && self->grid.state != resting) {
        self->grid.state = resting;
        for (int i = 0; i < plate_count; ++i) {
            func_0023C898(models[i]->animator, 0);
            func_0023CB54(models[i]->animator);
            models[i]->shown = 1;
            for (int j = 0; j < 3; ++j)
                plates[i]->position[j] = homes[i][j];
            plates[i]->collides = 1;
        }
    }
    return AE3_NEXT(func_001AB340)(self);
}

/* The makers' motion of a plate: it trembles for one and two thirds of a second and then drops with 341 units a second.
 * A trembling plate still carries, because one sees a floor. */
static int stands(int i)
{
    return delays[i] > 0 || func_0023CAC8(models[i]->animator, 0) < 1.65f;
}

AE3_WRAP(void, func_001AD16C, (struct Grid *grid, const char *model)) /* enemy_MonkeyRobotFloorGrid_update */
{
    int ours = robot && grid == &robot->grid && grid->models;
    int away = ours && grid->state != resting;
    int dropping = away && grid->state == falling;
    if (dropping)
        for (int i = 0; i < plate_count; ++i)
            if (delays[i] == D_00635488)          /* exactly 0 behind the subtraction would leave the plate without a motion */
                delays[i] /= 2;
    AE3_NEXT(func_001AD16C)(grid, model);
    if (!away)
        return;
    for (int i = 0; i < plate_count; ++i) {
        struct Plate *p = plates[i];
        if (grid->state == falling) {
            p->collides = stands(i);
            continue;
        }
        p->collides = grid->state == resting;
        /* The grid has rewound the fall clips. Its return moves the models
         * as a group. Leaving all 63 clips active slows play even after
         * the floor has settled. Release them once on that transition. */
        if (dropping) func_0023CB54(models[i]->animator);
        for (int j = 0; j < 3; ++j)               /* the entity places its model anew in every picture */
            p->position[j] = p->collides ? homes[i][j] : models[i]->position[j];
    }
}
