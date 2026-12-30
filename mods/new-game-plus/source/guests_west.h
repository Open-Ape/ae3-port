#ifndef GUESTS_WEST_H
#define GUESTS_WEST_H
#include "ground.h"

/* Layout of the live game objects in game/monkeys/{profile,model,senses}.h. */
struct Vec { f32 x, y, z, w; };
struct Puppet { u8 pad[0x40]; struct Vec pos, dir; };
struct Memory {
    u8 pad[0x10];
    s32 alarm;
    u8 enemy[12];
    struct Vec target;
    u8 sees, suspicious;
    u8 pad32[10];
    u8 friend;
    u8 pad3d[3];
    f32 friendly;
};
_Static_assert(__builtin_offsetof(struct Memory, target) == 0x20 &&
               __builtin_offsetof(struct Memory, friendly) == 0x40, "monkey senses");

/* Live pathSequence_construct record, after the area file has been read.
 * Directions are vectors, not destinations. The game borrows both arrays. */
struct Cue {
    _Alignas(16) char name[32];
    struct Vec place, direction;
    const char (*verbs)[32];
    s32 count;
    const char (*args)[32];
    s32 arguments;
    const struct Cue *const *next;
    s32 links;
    u32 flags;
};
_Static_assert(sizeof(struct Cue) == 0x60 && __builtin_offsetof(struct Cue, flags) == 0x58, "action point");
enum { IN_ORDER = 1, IN_PLACE = 2 };
extern void *func_00316C64(void *body, const struct Cue **start, s32 run); /* monkeyProcess_createRoute */
extern void *func_0030D124(void *body, s32 once); /* monkeyProcess_createLookAround */
extern void *func_0030D250(void *body, const struct Cue **escape, s32 skip_notice); /* monkeyProcess_createAlarmed */
extern void *func_0030D1FC(void *body, const struct Cue **start); /* monkeyProcess_createCalm */
extern void *func_0030D0DC(void *body); /* monkeyProcess_createNotice */
extern void func_003167E0(void *senses, s32 alarm); /* senses_reset */
const struct Cue *hall_action(const char *name, const struct Cue *original);
const struct Cue *film_action(const char *name, const struct Cue *original);
const struct Cue *deck_action(void);
const struct Cue *aisle_action(void);

struct Ape {
    void *parts, *entity;
    struct Profile *row;
    u32 options;
    void *motions;
    struct Puppet *model;
    void *turn, *feet;
    struct Memory **senses;
    void *events, *mesh, *range, *triangle, *gadget;
    s32 mood;
    u8 gone, reserved[3];
    s32 surface;
    f32 stamina, mentality, madness;
};
struct Normal {
    void *table;
    struct Ape *body;
    u8 pad[0x20];
    void *task;
    s32 result;
    u8 flags[2], hit, pad2[13];
    u8 blow[32];                     /* the hit that flag means */
    f32 power;                       /* zero for a net */
};
struct Hero { struct Vec pos, dir; };
struct Role {
    const struct Guest *guest;
    void (*idle)(struct Normal *, const struct Hero *);
    int handles_hit;
};
extern void *func_003153A0(struct Ape *); /* monkeyProcess_createMad */
extern void *func_00316328(struct Ape *); /* monkeyProcess_createSearch */
extern void *func_003162E4(struct Ape *); /* monkeyProcess_createFlee */
extern s32 func_002767B8(struct Puppet *, const char *, s32); /* Puppet_showAttached */
struct Profile *cast(const struct Role *role);
int ended(struct Normal *p);
void motion(struct Normal *p, const char *name);
#endif
