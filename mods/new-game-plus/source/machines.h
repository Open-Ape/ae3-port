#ifndef NGP_MACHINES_H
#define NGP_MACHINES_H
#include "ground.h"

/* The robot machine of the makers, zak_gen_nrm. `self` is its GroundGenerator, which lies 0xA0 behind the start of its entity. */
#define AT(type, base, offset) (*(type *)((char *)(base) + (offset)))
#define NAME_OF(self) ((const char *)(self) - 0x90)
#define SPOT(self) ((f32 *)((char *)(self) - 0x70))
#define ENEMY_PART(self) ((void *)((char *)(self) - 0x48))
#define MAKER_PART(self) ((void *)((char *)(self) - 0x40))
#define LIFE(self) AT(f32, self, 0x50C)
#define EYES(self) ((char *)(self) + 0x7D8)
#define LIVING(self) AT(s32, self, 0x86C)
#define TARGET(self) AT(void *, self, 0x8CC)
#define FLYING(self) AT(s32, self, 0x8D0)
#define BALLS(self) ((void **)((char *)(self) + 0x8D4))
enum { SLOTS = 16 };

/* A machine that throws by itself while somebody is near. Its robots take the places of a few that stand there today. */
struct Nest {
    const struct Place *place;
    const char *machines[3];         /* their points, ends with 0 */
    const char *instead[4];          /* robots of today that are thrown instead of standing there */
    const char *others[4];           /* robots of today that count too */
    f32 reach, first, every, after_hit; /* how near the hero has to be; seconds */
    int own, all;                    /* most robots of one machine, and most together with the others */
    int reward[3];                   /* one saved bit per machine in the same order */
    int treasure;                    /* a table of dropitemprof.exdb: 0 and 1 are those of robots, 1 is the richer one */
};
extern const struct Nest *const nests[];
extern const struct Place dragon, junglebath, factory;

extern void func_004B2CE0(void *part, s32 count);       /* GroundGeneratorEnemyPart_attack */
extern s32 func_00194F8C(void *self, s32 ball);         /* GroundGenerator_removeThrownEnemy */

const struct Place *here(void);      /* this piece's place in which the hero is, or 0 */
void machines_begin(void);           /* an area is entered: nothing is known of its machines */
int parts_ready(void);               /* the model is loaded */
void *find_named(const char *name);
int is_broken(const char *name);     /* broken in this visit */
void drop_ball(void *self, void *ball);

/* the hall of the dragon */
void hall_reset(void);
int hall_index(const void *self);
int hall_throw(void *self);          /* whether somebody has ordered a ball */
void hall_thrown(void *self, void *ball);
void hall_hit(void *self);
void hall_made(const char *name);

/* the bath and the factory */
void nest_reset(void);
void nest_step(void *self);
void nest_hit(void *self);
int nest_replaces(const char *name);
int nest_throw(void *self);
void nest_thrown(void *self, void *ball);

/* machines.c */
void call_out(void);                 /* somebody has been found */
void aim(void *ball, const f32 *goal, f32 seconds); /* a new way: there in so many seconds */
#endif
