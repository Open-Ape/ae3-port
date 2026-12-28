/* What all machines share: the two table rows which the discs lack, and the ways into the game's own class. */
#include "machines.h"

extern s32 func_003713F8(void *, const char *);  /* Variables_getNumber */

const struct Place *here(void)
{
    static const struct Place *const rooms[] = {&dragon, &junglebath, &factory};
    for (unsigned i = 0; i < COUNT(rooms); ++i)
        if (is_here(rooms[i], func_00207F78()))
            return playable() ? rooms[i] : NULL;
    return NULL;
}

void machines_begin(void)
{
    hall_reset();
    nest_reset();
}

int parts_ready(void)
{
    static const _Alignas(16) char machine[32] = "zak_gen_nrm", ball[32] = "zak_gnd_nrm_head", robot[32] = "zak_gnd_nrm";
    return func_00253260(func_00253074(), machine) >= 0 && func_00253260(func_00253074(), ball) >= 0 &&
           func_00253260(func_00253074(), robot) >= 0;
}

void *find_named(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    return func_0020B130(key);
}

int is_broken(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    return func_003713F8(func_00271764(), key) != 0;
}

/* As the game does it after a landing: out of the list, then its own way to go. */
void drop_ball(void *self, void *ball)
{
    if (!func_00194F8C(self, (s32)ball))
        return;
    --LIVING(self); /* Generate counted it. No robot will call removeOne for a discarded ball. */
    (*(void (**)(void *))(AT(char *, ball, 0) + 4))(ball);
}

/* The sound with which its robots find somebody. The machine has a motion FIND for it, but its class cannot play that one: the end of
 * the motion looks for an action that nobody has begun. */
void call_out(void)
{
    static const _Alignas(16) char sound[32] = "COM3_Hakkenn";
    func_00362178(sound);
}

/* The game throws with 50 units in a second along the ground, whatever the way. A ball is twelve corners with a velocity in a frame
 * each; all of them get the same change, so that it goes on turning. Gravity subtracts 1.96 * dt before each move. */
void aim(void *ball, const f32 *goal, f32 seconds)
{
    f32 (*corner)[8] = (void *)((char *)ball + 0x10);
    const f32 *center = (const f32 *)((char *)ball + 0x10 + 0x180);
    f32 time = D_00635488;
    for (int axis = 0; axis < 3; ++axis) {
        f32 now = 0, wanted = (goal[axis] - center[axis]) * time / seconds + (axis == 1 ? 0.98f * (seconds + time) : 0);
        for (int i = 0; i < 12; ++i)
            now += corner[i][4 + axis];
        for (int i = 0; i < 12; ++i)
            corner[i][4 + axis] += wanted - now / 12;
    }
}

/* ---- The rows ---- */

static _Alignas(16) char machine_row[0x260], plan_row[2][0xC0];

AE3_WRAP(void *, func_0018A028, (const void *key)) /* enemy_System_findProfileOrDefault */
{
    if (!here() || !same(key, "zak_gen_nrm"))
        return AE3_NEXT(func_0018A028)(key);
    static const _Alignas(16) char flying[32] = "zak_gen_sky";
    const char *pattern = AE3_NEXT(func_0018A028)(flying);
    copy_bytes(machine_row, pattern, sizeof machine_row);
    name32(machine_row, "zak_gen_nrm");
    AT(s32, machine_row, 0x24C) = 35;
    name32(machine_row + 0x140, "zak_gen_nrm");
    name32(machine_row + 0x120, "zak_gen_nrm");
    name32(machine_row + 0x40, "anim_zak_gen_nrm");
    name32(machine_row + 0xC0, "zak_gen_eye_o");
    name32(machine_row + 0xA0, "clutanim_zak_gen_nrm");
    return machine_row;
}

AE3_WRAP(void *, func_00181858, (const void *key)) /* generatorProfile_find */
{
    int hall = same(key, "ngp_hall");
    if (!here() || (!hall && !same(key, "ngp_nest")))
        return AE3_NEXT(func_00181858)(key);
    static const _Alignas(16) char pattern[32] = "boss1_a";
    const void *old = AE3_NEXT(func_00181858)(pattern);
    char *row = plan_row[!hall];
    if (!old)
        return AE3_NEXT(func_00181858)(key);
    copy_bytes(row, old, sizeof plan_row[0]);
    name32(row, key);
    name32(row + 0x20, hall ? "zak_gnd_knt" : "zak_gnd_nrm");
    AT(f32, row, 0x60) = 0;          /* it sees nobody: this file says when it throws */
    AT(f32, row, 0x64) = hall ? 0 : 20;
    AT(f32, row, 0x70) = 0;
    return row;
}

/* ---- The entities ---- */

AE3_WRAP(void, func_004C30E4, (void *spawner, struct Placement *row)) /* enemy_EnemySpawner_take */
{
    if (here()) {
        int ours = row->name[0] == 'e' && row->name[5] == '_' && row->name[6] == 'n' && row->name[7] == 'g' && row->name[8] == 'p';
        if (ours && !parts_ready()) {
            ae3_log("%s stays away: its model is not there.", row->name);
            return;
        }
        if (!ours && nest_replaces(row->name))
            return;
        AE3_NEXT(func_004C30E4)(spawner, row);
        if (ours)
            hall_made(row->name);
        return;
    }
    AE3_NEXT(func_004C30E4)(spawner, row);
}

static int ours(const void *self)
{
    static const char prefix[] = "enemy_ngp_";
    for (int i = 0; prefix[i]; ++i)
        if (NAME_OF(self)[i] != prefix[i])
            return 0;
    return 1;
}

AE3_WRAP(s32, func_00195C40, (void *self, void *event)) /* GroundGenerator_update */
{
    if (ours(self) && here() != &dragon)
        nest_step(self);
    return AE3_NEXT(func_00195C40)(self, event);
}

AE3_WRAP(s32, func_00194DCC, (void *self, void *machine, void *other, s32 kind, void *hit)) /* GroundGenerator_onHit */
{
    if (!ours(self))
        return AE3_NEXT(func_00194DCC)(self, machine, other, kind, hit);
    f32 before = LIFE(self);
    if (before <= 0)
        return 0;                    /* it is bursting: a second blow would begin that again */
    s32 result = AE3_NEXT(func_00194DCC)(self, machine, other, kind, hit);
    if (LIFE(self) < before) {
        if (here() == &dragon)
            hall_hit(self);
        else
            nest_hit(self);
    }
    return result;
}

AE3_WRAP(void, func_00194FE4, (void *handler, s32 a, s32 b, char **words)) /* GroundGeneratorCommands_onSignal */
{
    void *self = AT(char *, handler, 4) + 0x10;
    if (!ours(self) || !same(words[0], "Generate")) {
        AE3_NEXT(func_00194FE4)(handler, a, b, words);
        return;
    }
    int hall = here() == &dragon;
    if (LIFE(self) <= 0 || FLYING(self) >= SLOTS)
        return;
    if (hall ? !hall_throw(self) : !nest_throw(self))
        return;
    void *old[SLOTS];
    copy_bytes(old, BALLS(self), sizeof old);
    AE3_NEXT(func_00194FE4)(handler, a, b, words);
    for (int i = 0; i < SLOTS; ++i)
        if (BALLS(self)[i] && BALLS(self)[i] != old[i]) {
            if (hall)
                hall_thrown(self, BALLS(self)[i]);
            else
                nest_thrown(self, BALLS(self)[i]);
        }
}
