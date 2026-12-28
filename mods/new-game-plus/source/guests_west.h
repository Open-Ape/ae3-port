#ifndef GUESTS_WEST_H
#define GUESTS_WEST_H
#include "ground.h"

/* Layout of the live game objects in game/monkeys/{profile,model,senses}.h. */
struct Costume {
    _Alignas(16) char name[32], alternate[32], base[32], club[32], config[32];
    char escape[3][32], guard[32], idle[2][32], far[32], mad[2][32], net[32], options[32];
    char part[7][32], eye[32], hand[32], hand_event[32];
    f32 alert_delay, alert_dist, alert_look, interval_max, interval_min;
    f32 madness, mentality, recover, parry, accel, run, stamina, regain, swim;
    f32 near, angle, offset, sight[10], interval, height, walk;
    s32 number;
};
_Static_assert(sizeof(struct Costume) == sizeof(struct Profile), "monkey profile");
struct Vec { f32 x, y, z, w; };
struct Puppet { u8 pad[0x40]; struct Vec pos, dir; };
struct Memory { u8 pad[0x20]; struct Vec target; };
struct Ape {
    void *parts, *entity;
    struct Costume *row;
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
struct Costume *cast(const struct Role *role);
int ended(struct Normal *p);
void motion(struct Normal *p, const char *name);
#endif
