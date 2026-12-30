#include "scene.h"
#include "ground.h"

extern void func_00406558(void *, const f32 *, const f32 *, const f32 *);
static _Alignas(16) f32 from[4], to[4], direction[4];
static const _Alignas(16) f32 up[4] = {0, -1, 0, 0};
static _Alignas(16) char place[32];                    /* the area in which it was asked for */
static f32 remaining;

void look(const f32 eye[3], const f32 target[3], f32 seconds)
{
    for (int i = 0; i < 3; ++i) {
        from[i] = eye[i];
        to[i] = target[i];
        direction[i] = to[i] - from[i];
    }
    from[3] = to[3] = 1;
    name32(place, func_00207F78());
    remaining = seconds;
}

static const struct OldDoor *pending;
static int first;

void reset_return(void) { pending = NULL; }

void remember_return(const char *area, const char *start)
{
    const char *here = func_00207F78();
    if (pending && same(here, pending->area)) reset_return();
    EACH_IN(here, i) {
        const struct Place *p = *i;
        const struct OldDoor *d = p->old_door;
        if (d && same(area, d->area) && same(start, d->start) && d->inside() && p->open_riddle()) {
            pending = d;
            first = 1;
            return;
        }
    }
}

/* The first StagePlaying update starts the spiral. Give the door two
 * seconds after the transition has actually finished. */
void show_return(void)
{
    if (!pending || !same(func_00207F78(), pending->area)) return;
    if (first) {
        first = 0;
        return;
    }
    if (!playable() || (u8)func_0026CC60() || (u8)func_0037D360() || (pending->idle && !pending->idle())) return;
    look(pending->eye, pending->target, 2);
    ae3_log("%s old door in view", pending->area);
    reset_return();
}

static int returning(void)
{
    return pending && pending->hold && same(func_00207F78(), pending->area) && playable() && !(u8)func_0037D360();
}

/* Both the input pass and the picture can be first to notice a cut. */
static int looking(void)
{
    if (remaining <= 0) return 0;
    if (!same(func_00207F78(), place) || (u8)func_0037D360()) {
        remaining = 0;
        return 0;
    }
    return 1;
}

/* The direction of travel comes from the displayed camera. Suppress that
 * result only. Leave pad sampling, buttons, turn history and the second
 * stick alone. The game recomputes both values on the next field. */
AE3_WRAP(void, func_0026F184, (void)) /* stickInputs_update */
{
    AE3_NEXT(func_0026F184)();
    if (!looking() && !returning()) return;
    u8 *left = D_00649730 + 0x10;
    *(f32 *)(left + 0x50) = 0;
    for (int i = 0; i < 4; ++i)
        ((f32 *)(left + 0x30))[i] = 0;
}

AE3_WRAP(void, func_00254280, (u8 **camera))
{
    if ((void *)camera == D_0064943C && looking()) {
        u8 *lens = *camera;
        func_00406558(lens + 0x80, from, direction, up);
        copy_bytes(lens + 0xc0, from, 16);
        copy_bytes(lens + 0xd0, to, 16);
        copy_bytes(lens + 0xe0, up, 16);
        if (*(const u32 *)(func_0020B288() + 0x408))  /* no running actors in pause */
            remaining -= D_00635488;
#ifdef NGP_TEST_BUILD
        if (remaining <= 0) ae3_log("Door look complete in %s", place);
#endif
    } else if ((void *)camera == D_0064943C) {
        u8 *lens = *camera;
        const f32 *eye = (const f32 *)(lens + 0xc0), *aim = eye + 4;
        f32 dip = raft_dip(aim);
        /* Only pitch the ordinary upright view. Leave camera roll,
         * the game's targets and the stick direction alone. */
        const f32 *vertical = aim + 4;
        if (dip > 0 && vertical[0] == 0 && vertical[1] == -1 && vertical[2] == 0 &&
            *(const f32 *)(lens + 0x90) == 0) {
            _Alignas(16) f32 view[4] = {aim[0]-eye[0], aim[1]-eye[1]-dip, aim[2]-eye[2], 0};
            func_00406558(lens + 0x80, eye, view, up);
        }
    }
    AE3_NEXT(func_00254280)(camera);
}
