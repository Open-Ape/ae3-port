#include "guests_west.h"

extern void func_0027651C(struct Puppet *, s32); /* Puppet_show */

/* The guest of this area. The number belongs to nobody else. */
static const struct Role *current;
static int is_current(const struct Ape *b) { return current && b->row->number == current->guest->number; }

/* The base has put a copy of a local monkey's row into the table of this area. Leave out what its pattern does with
 * the things of its own place. */
struct Costume *cast(const struct Role *role)
{
    current = NULL;
    struct Costume *s = (struct Costume *)profile_of(role->guest->name);
    if (!s || func_0036EED0() < 192 * 1024) return NULL;
    name32(s->options, "");
    for (unsigned i = 0; i < COUNT(s->escape); ++i)
        name32(s->escape[i], "");
    current = role;
    return s;
}

void motion(struct Normal *p, const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    p->task = func_0030C15C(p->body, key, 1.0f, 0.0f);
}

/* Asks what the guest does now to stop at once. In a leap that takes until the feet are on the ground. */
int ended(struct Normal *p) { return !p->task || (u8)func_003161B8(&p->task, 0, 0, 1); }

/* Lend only NormalProcess's calm step to the role. Its child stays in the
 * game's task slot, so an interrupt, a net or death destroys it normally. */
int west_calm(struct Normal *p, s32 stop) /* see hooks.c. Zero: not one of these guests */
{
    const struct Role *role = current;
    if (!is_current(p->body) || stop || (p->hit && !role->handles_hit) || (u8)func_00317714(p->body))
        return 0;

    static const _Alignas(16) char name[32] = "player";
    const u8 *player = func_0020B150(name);
    const u8 *body = hero_body(player);
    if (!body) return 1;
    struct Hero hero = {*(const struct Vec *)(player + 0x30), *(const struct Vec *)(body + 0xe0)};
    role->idle(p, &hero);
    if (p->task) func_003161B8(&p->task, 0, 0, 0);
    return 1;
}

/* StageCatching can start the pose directly, without a clearStage command.
 * Hide before the player is repositioned, even if entity updates are paused. */
AE3_WRAP(void *, func_00207CA0, (void *field, s32 pose)) /* StageClearing_create */
{
    if (current && pose && playable()) {
        _Alignas(16) char name[32];
        name32(name, current->guest->name);
        const u8 *e = func_0020B150(name);
        struct Ape *b = e ? *(struct Ape **)(e + 0x60) : NULL;
        if (b && is_current(b)) {
            func_0027651C(b->model, 0);
            b->gone = 1;
        }
    }
    return AE3_NEXT(func_00207CA0)(field, pose);
}
