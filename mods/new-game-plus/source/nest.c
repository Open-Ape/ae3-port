/* A machine in the open: it throws while somebody is near, a few robots and never more. */
#include "machines.h"

#define PATIENCE 9.0f                /* a ball that has not come to rest by then lies where no robot can stand */
#define BURST 1.1f                   /* the game's own five bangs */
enum { MOST = 3 };
static struct State { void *self; f32 wait, age[SLOTS], burst; void *ball[SLOTS]; u8 seen, paid; } states[MOST];

static const struct Nest *nest(void)
{
    const struct Place *p = here();
    for (const struct Nest *const *n = nests; p && *n; ++n)
        if ((*n)->place == p)
            return *n;
    return NULL;
}

void nest_reset(void)
{
    for (int i = 0; i < MOST; ++i)
        states[i] = (struct State){0};
}

static int has_point(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    return D_00649D60 && func_0027240C(D_00649D60, key);
}

/* Whoever stands there today comes out of a machine instead: the first out of the first, and so on; what is over, out of the first
 * too. When that one is broken and the area is entered anew in this visit, he stands there again. */
int nest_replaces(const char *name)
{
    const struct Nest *n = nest();
    if (!n || !parts_ready() || !has_point(n->machines[0]))
        return 0;
    for (unsigned i = 0; i < COUNT(n->instead) && n->instead[i]; ++i)
        if (same(name, n->instead[i])) {
            const char *owner = n->machines[i < MOST && n->machines[i] ? i : 0];
            return has_point(owner) && !is_broken(owner);
        }
    return 0;
}

static struct State *state_of(const struct Nest *n, void *self)
{
    for (int i = 0; i < MOST && n->machines[i]; ++i)
        if (same(n->machines[i], NAME_OF(self))) {
            if (states[i].self != self)
                states[i] = (struct State){.self = self, .wait = n->first};
            return states + i;
        }
    return NULL;
}

void nest_hit(void *self)
{
    const struct Nest *n = nest();
    struct State *s = n ? state_of(n, self) : NULL;
    if (!s)
        return;
    s->wait = n->after_hit;
    if (LIFE(self) <= 0) {
        /* A ball can land and make another robot during the five explosions. */
        for (int i = 0; i < SLOTS; ++i) {
            if (BALLS(self)[i])
                drop_ball(self, BALLS(self)[i]);
            s->ball[i] = NULL;
        }
    }
}

void nest_thrown(void *self, void *ball)
{
    const struct Nest *n = nest();
    struct State *s = n ? state_of(n, self) : NULL;
    for (int i = 0; s && i < SLOTS; ++i)
        if (!s->ball[i]) {
            s->ball[i] = ball;
            s->age[i] = 0;
            return;
        }
}

static int flying(const void *self, const void *ball)
{
    for (int i = 0; i < SLOTS; ++i)
        if (BALLS(self)[i] == ball)
            return 1;
    return 0;
}

/* Only the repeatable enemies of these machines. Leave ordinary robots, the factory
 * manager and other users of the same drop tables alone. Restore on nested updates. */
static int from_nest;
AE3_WRAP(void, func_004B26D4, (void *enemy)) /* EnemyEntity_default_doUpdate */
{
    if (!states[0].self && !states[1].self) {
        AE3_NEXT(func_004B26D4)(enemy);
        return;
    }
    int old = from_nest;
    void *maker = AT(u32, enemy, 0x44) >= 0x9A0 ? AT(void *, enemy, 0x320) : NULL;
    from_nest = (states[0].self && maker == MAKER_PART(states[0].self)) ||
                (states[1].self && maker == MAKER_PART(states[1].self));
    AE3_NEXT(func_004B26D4)(enemy);
    from_nest = old;
}

AE3_WRAP(void, func_0020A7C8, (const void *spot, s32 amount, s32 table, void *tally)) /* dropItems */
{
    if (!from_nest || tally || amount != 0)
        AE3_NEXT(func_0020A7C8)(spot, amount, table, tally);
}

extern s32 func_0017956C(void *robot, void *source, s32 part, void *hit);         /* GroundEnemy_onHit */
extern u64 D_006A2F28;                                                           /* the number of the last hit */

extern void *D_00647A5C;                         /* all objects: 256 places behind two words */

/* Its robots fall over with it: a real hit from the machine's side, through the game's own function, which takes a hit
 * without a source for the hero's. A robot knows its maker, at 0x320. */
static void orphan(void *self)
{
    static _Alignas(16) char hit[0x50];
    const f32 *from = SPOT(self);
    char **object = (char **)((char *)D_00647A5C + 8);
    for (int i = 0; i < 256; ++i) {
        char *e = object[i];
        if (!e || AT(s32, e, 0x48) != 4 || AT(u32, e, 0x4C) >= 2 || AT(u32, e, 0x44) < 0x9A0 || AT(void *, e, 0x320) != MAKER_PART(self))
            continue;
        char *robot = e + 0xD0;
        if (AT(f32, robot, 0xA8) <= 0) /* already falling, with debris of its own */
            continue;
        const f32 *spot = (const f32 *)(AT(char *, robot, 0x14) + 0x40);
        f32 *way = (f32 *)hit;
        way[0] = spot[0] - from[0] + 0.01f;      /* never no way at all */
        way[1] = 0;
        way[2] = spot[2] - from[2];
        for (int k = 0; k < 3; ++k)
            way[4 + k] = spot[k];
        way[7] = 1;
        AT(f32, hit, 0x20) = 1000;
        AT(u64, hit, 0x40) = ++D_006A2F28;
        func_0017956C(robot, NULL, 0, hit);
    }
}

/* Check again at the actual release. The other lid may have been opening when
 * this machine asked for the last place. */
static int space_for(const struct Nest *n, void *self)
{
    int all = 0;
    for (int i = 0; i < MOST && n->machines[i]; ++i) {
        char *entity = find_named(n->machines[i]);
        if (entity)
            all += LIVING(entity + 0xA0);
    }
    for (unsigned i = 0; i < COUNT(n->others) && n->others[i]; ++i)
        all += find_named(n->others[i]) != NULL;
    for (unsigned i = 0; i < COUNT(n->instead) && n->instead[i]; ++i)
        all += find_named(n->instead[i]) != NULL;
    return LIVING(self) < n->own && all < n->all;
}

int nest_throw(void *self)
{
    const struct Nest *n = nest();
    return n && space_for(n, self);
}

void nest_step(void *self)
{
    const struct Nest *n = nest();
    struct State *s = n ? state_of(n, self) : NULL;
    if (!s)
        return;
    f32 time = D_00635488;
    for (int i = 0; i < SLOTS; ++i) {
        if (!s->ball[i])
            continue;
        s->age[i] += time;
        if (!flying(self, s->ball[i]))
            s->ball[i] = NULL;
        else if (s->age[i] > PATIENCE) {
            drop_ball(self, s->ball[i]);
            s->ball[i] = NULL;
        }
    }
    if (LIFE(self) <= 0) {
        s->burst += time;
        if (!s->paid && s->burst > BURST) {
            s->paid = 1;
            orphan(self);
            /* The bath, west factory and east factory each pay once in the story. */
            if (grant_mark(n->reward[s - states], 0))
                AE3_NEXT(func_0020A7C8)(SPOT(self), 1, n->treasure, 0);
        }
        return;
    }
    const char *hero = func_00221644();
    if (!hero)
        return;
    const f32 *a = (const f32 *)(hero + 0x30), *b = SPOT(self);
    f32 x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    int near = x * x + z * z < n->reach * n->reach && y > -40 && y < 80;
    if (near && !s->seen) {
        s->seen = 1;
        call_out();
    }
    struct State *partner = NULL;
    f32 interval = n->every;
    if (n->machines[1]) {
        char *other = find_named(n->machines[s == states ? 1 : 0]);
        if (other && LIFE(other + 0xA0) > 0)
            partner = state_of(n, other + 0xA0);
        else {
            interval *= 0.5f;
            if (s->wait > interval)
                s->wait = interval;
        }
    }
    if (s->wait > 0)
        s->wait -= time;
    if (!near || s->wait > 0)
        return;
    if (!space_for(n, self))
        return;
    /* Generate counts a ball as living from launch. Stagger requests even on the first approach. */
    s->wait = interval;
    if (partner && partner->wait < interval * 0.5f)
        partner->wait = interval * 0.5f;
    func_004B2CE0(ENEMY_PART(self), 1);
}
