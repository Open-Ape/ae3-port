/* The dragon's helpers come out of the two machines in his windows. He never waits for them: whatever a machine does, the knight
 * comes at the game's own time or not at all, by the game's own function, with his own name. */
#include "machines.h"

extern void func_00181BB8(void *generator);      /* EnemyGenerator_cancel */
extern void func_002782E0(void *puppet);         /* Puppet_update */

/* Seconds, from his call on. He stamps for LEAD before it, and there the lids begin to open, so that the balls fly when he calls.
 * Today a knight stands on the ground after 2.43. The ball opens in the air, away from the landing spot. */
#define LEAD 2.12f
#define OPENING 1.75f                /* two motions in one: the lid needs twice as long by itself */
#define ARRIVAL 2.43f
#define OPEN_AT 1.20f
#define FALL_HEIGHT (49.0f * (ARRIVAL - OPEN_AT) * (ARRIVAL - OPEN_AT))
#define LATEST_THROW 0.8f
#define SHUT 10.0f

enum { KNIGHTS = 4, MACHINES = 2 };
static struct Knight { u8 waits, called; void *ball, *self; f32 age; } knights[KNIGHTS];
static struct Window { f32 shut, opens; u8 there, lit; s32 orders; } windows[MACHINES];
static u8 stamping;                   /* 2 in the field in which he waits, then down to 0 */
static const char *const kind = "zak_gnd_knt";

void hall_reset(void)
{
    for (int i = 0; i < KNIGHTS; ++i)
        knights[i] = (struct Knight){0};
    for (int i = 0; i < MACHINES; ++i)
        windows[i] = (struct Window){0};
    stamping = 0;
}

static const char *name_of(int machine) { return machine ? "enemy_ngp_w1" : "enemy_ngp_w0"; }

int hall_index(const void *self) { return NAME_OF(self)[11] == '1'; }

/* The eyes stay on their darkest colors until the fight begins. */
static void eyes(void *self, int on)
{
    AT(u8, EYES(self), 0x55) = !on;
    if (!on)
        AT(f32, EYES(self), 0x50) = 0;
}

void hall_made(const char *name)
{
    if (here() != &dragon)
        return;
    int i = name[11] == '1';
    char *entity = find_named(name);
    windows[i] = (struct Window){.there = entity != NULL};
    if (entity)
        eyes(entity + 0xA0, 0);
}

/* The machines are gone when the game takes all enemies away. */
static void *machine(int i)
{
    char *entity = windows[i].there ? find_named(name_of(i)) : NULL;
    return entity ? entity + 0xA0 : NULL;
}

/* The knight falls for the rest of White's 2.43 seconds under his own gravity (98). */
static f32 *opening(int n, f32 out[3])
{
    static _Alignas(16) char from[32] = "zako0_point", to[32] = "zako0_target";
    from[4] = to[4] = '0' + n;
    f32 *a = (f32 *)((char *)func_0027240C(D_00649D60, from) + 0x20);
    const f32 *b = (f32 *)((char *)func_0027240C(D_00649D60, to) + 0x20);
    for (int i = 0; i < 3; ++i)
        out[i] = a[i] + (b[i] - a[i]) * (OPEN_AT / ARRIVAL);
    out[1] = b[1] + FALL_HEIGHT;
    return a;
}

static void aim_at_opening(int n, void *ball, f32 flight)
{
    f32 goal[3];
    opening(n, goal);
    aim(ball, goal, flight);
}

static int fighting(void)
{
    /* Energy can be gone before the controller has switched to PLAYER_DIE. */
    return AT(f32, D_00649910, 8) > 0 && func_00221644() && func_00108AB8();
}

AE3_WRAP(void, func_0010B974, (const char *group, s32 count, const char *type, f32 height)) /* boss_throwEnemy */
{
    if (here() != &dragon || count != 1 || !same(type, kind)) {
        AE3_NEXT(func_0010B974)(group, count, type, height);
        return;
    }
    int n = group[0] == 'z' && group[1] == 'a' && group[2] == 'k' && group[3] == 'o' &&
            group[4] >= '0' && group[4] <= '3' && !group[5] ? group[4] - '0' : -1;
    /* A hit earns ten seconds without reinforcements from this window. Check at the call,
     * so a lid that reopened during the stamp does not miss an extra round. */
    if (n >= 0 && (!fighting() || windows[n & 1].shut > 0 || is_broken(name_of(n & 1))))
        return;
    if (n < 0 || !knights[n].waits || machine(n & 1) != knights[n].self) {
        AE3_NEXT(func_0010B974)(group, count, type, height);
        return;
    }
    struct Knight *k = knights + n;
    char name[] = "enemy_zako00";
    name[10] += n;
    if (!find_named(name)) {         /* take the same decision as White, at the call */
        k->called = 1;
        k->age = 0;
        if (k->ball)
            aim_at_opening(n, k->ball, OPEN_AT);
    }
}

/* Who is missing when the dragon begins to stamp comes out of the machines. */
static void open_lids(void)
{
    char name[] = "enemy_zako00";
    for (int n = 0; n < KNIGHTS; ++n) {
        int i = n & 1;
        void *self = machine(i);
        name[10] = '0' + n;
        if (!self || LIFE(self) <= 0 || windows[i].shut > 0 || knights[n].waits || find_named(name))
            continue;
        knights[n] = (struct Knight){.waits = 1, .self = self, .age = -LEAD};
        ++windows[i].orders;
        windows[i].opens = LEAD - OPENING;
    }
}

/* The next knight who waits for this machine. */
static struct Knight *next_of(void *self)
{
    for (int n = 0; n < KNIGHTS; ++n)
        if (knights[n].waits && !knights[n].ball && knights[n].self == self)
            return knights + n;
    return NULL;
}

int hall_throw(void *self) { return next_of(self) != NULL; }

void hall_thrown(void *self, void *ball)
{
    struct Knight *k = next_of(self);
    k->ball = ball;
    aim_at_opening(k - knights, ball, OPEN_AT - k->age);
    AT(void *, ball, 0x360) = NULL;  /* nobody hears of its landing: hall_step() knows the time */
    AT(f32, ball, 0x36C) = 0.1f;     /* it goes through the arch and does not roll */
}

void hall_hit(void *self)
{
    struct Window *w = windows + hall_index(self);
    w->shut = SHUT;
    w->orders = 0;
    /* An airborne ball continues. An unlaunched order cannot survive the hit or block the next group. */
    func_00181BB8((char *)self + 0x860);
    for (int n = 0; n < KNIGHTS; ++n)
        if (knights[n].waits && !knights[n].ball && knights[n].self == self)
            knights[n] = (struct Knight){0};
}

/* A missing signal gets the normal launch from the sill with just enough rise
 * to arrive on time. A real ball hands over to a descending knight above the floor. */
static void step_out(int n, int ball, f32 age)
{
    char group[] = "zako0";
    group[4] += n;
    f32 goal[3];
    f32 *a = opening(n, goal);
    if (!ball) {
        f32 left = ARRIVAL - age;
        f32 speed = 49.0f * left + (goal[1] - FALL_HEIGHT - a[1]) / left;
        AE3_NEXT(func_0010B974)(group, 1, kind, speed * speed / 196.0f);
        return;
    }
    f32 old[3] = {a[0], a[1], a[2]};
    copy_bytes(a, goal, sizeof old);
    AE3_NEXT(func_0010B974)(group, 1, kind, 0.0f);
    copy_bytes(a, old, sizeof old);
}

/* He begins to wait: he stamps, and 2.1 seconds later he calls. How his object looks inside differs between the discs, so this asks
 * only whether the function of that state runs. */
AE3_WRAP(void, func_00489A18, (void *boss)) /* boss_Dragon_stateWait */
{
    if (here() == &dragon) {
        if (!stamping) {
            open_lids();
            int woke = 0;
            for (int i = 0; i < MACHINES; ++i)
                if (machine(i) && !windows[i].lit) {
                    woke = windows[i].lit = 1;
                    eyes(machine(i), 1);
                }
            if (woke)
                call_out();
        }
        stamping = 2;
    }
    AE3_NEXT(func_00489A18)(boss);
}

static void hall_step(void)
{
    f32 time = D_00635488;
    if (stamping)
        --stamping;
    if (knights[0].waits || knights[1].waits || knights[2].waits || knights[3].waits) {
        void *dragon_body = find_named("Dragon");
        int state = dragon_body ? AT(s32, dragon_body, 0x58) : 0;
        if (state < 2 || state == 9 || state == 13 || state >= 15 || !fighting()) {
            for (int n = 0; n < KNIGHTS; ++n) {
                struct Knight *k = knights + n;
                if (k->ball && machine(n & 1) == k->self)
                    drop_ball(k->self, k->ball);
                *k = (struct Knight){0};
            }
            windows[0].orders = windows[1].orders = 0;
        }
    }
    for (int i = 0; i < MACHINES; ++i) {
        struct Window *w = windows + i;
        void *self = machine(i);
        if (w->shut > 0)
            w->shut -= time;
        if (!self)
            continue;
        if (w->orders && (w->opens -= time) <= 0) {
            func_004B2CE0(ENEMY_PART(self), w->orders);
            w->orders = 0;
        } else if (w->shut <= 0 && next_of(self) && w->opens <= 0)
            func_002782E0(AT(void *, self, 0x14)); /* a second time in this field */
    }
    for (int n = 0; n < KNIGHTS; ++n) {
        struct Knight *k = knights + n;
        if (!k->waits)
            continue;
        k->age += time;
        int gone = machine(n & 1) != k->self;
        if (gone || k->age >= (k->ball ? OPEN_AT : LATEST_THROW)) {
            int opened = !gone && k->ball != NULL;
            if (opened)
                drop_ball(k->self, k->ball);
            else if (!gone)
                func_00181BB8((char *)k->self + 0x860); /* a lost first Generate must not block the next group */
            if (!gone && k->called)
                step_out(n, opened, k->age);
            *k = (struct Knight){0};
        }
    }
}

AE3_WRAP(void, func_0010B244, (void *energy, void *boss)) /* boss_PlayerEnergy_watch */
{
    if (here() == &dragon)
        hall_step();
    AE3_NEXT(func_0010B244)(energy, boss);
}
