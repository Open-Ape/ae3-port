#ifndef NGP_GROUND_H
#define NGP_GROUND_H
#include "area_lines.h"
#include "game.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define EACH_PLACE(p) for (const struct Place *const *p = places; *p; ++p)
#define EACH_DOOR(d) for (const struct Door *const *d = doors; *d; ++d)
/* all places of this area that are in the game, in the order of places.h */
#define EACH_IN(area,p) EACH_PLACE(p) if (is_here(*p, area))
#define EACH_POINT(q,p) for (const struct Point *q = (p)->points; q && q->name[0]; ++q)
#define EACH_APE(m,p) for (const struct Guest *m = (p)->guests; m && m->name; ++m)

/* An alternate profile (e.g. a dismounted pilot) is the same catch. A portrait is a
 * compatible model in the player's book package, or zero to use this monkey's own.
 * copy: a monkey of this area to take as a pattern if the area has no profile called name.
 * The new one walks about on its own; what its pattern does belongs to the pattern's places.
 * process, body: what the copy does first instead (bailout_esc: he leaps out of something), and what it wears. */
struct Guest {
    const char *name, *alternate;
    int number, original, portrait;
    const char *color, *front, *back, *birthday;
    const char *copy, *process, *body;
    f32 alert_look;                  /* seconds looking for the player, or zero for the profile value */
};
/* include/game/monkeys/profile.h of the decompilation */
struct Profile {
    _Alignas(16) char name[32], alternate[32], process[32], club[32], config[32];
    char escape[3][32], guard[32], idle[2][32], far[32], mad[2][32], net[32], options[32];
    char parts[9][32], hand_event[32]; /* seven model slots, eyes and right hand */
    f32 alert_delay, alert_dist, alert_look, interval_max, interval_min;
    f32 madness, mentality, recover, parry, accel, run, stamina, regain, swim;
    f32 near, angle, offset, sight[10], interval, height, walk;
    s32 number;
};
_Static_assert(__builtin_offsetof(struct Profile, alert_look) == 0x348, "search pause");
_Static_assert(__builtin_offsetof(struct Profile, number) == 0x3b8, "monkey number");
_Static_assert(sizeof(struct Profile) == 0x3c0, "profile row layout");
struct Point {
    char name[32];
    f32 x, y, z, width, height, depth;
    int shape;                       /* 0 point, 1 box, 3 cylinder */
    const char *lines[6];
    f32 rotation[4];                 /* zero means upright, facing forward */
    int replace;                     /* ground-b: only move an existing row, keeping its other fields */
};
enum {
#define PLACE(p, n) p##_id = n,
#include "places.h"
#undef PLACE
    SAVED_PLACES = 32,               /* below: with a bit in the slot. The others change only what can be seen */
    PLACE_LIMIT = 64
};
struct Back { _Alignas(16) char area[32], start[32]; };
struct OldDoor {
    const char *area, *start;
    f32 eye[3], target[3];
    int (*inside)(void), (*idle)(void);
    int hold;                        /* the spiral already accepts movement here */
};
struct Place {
    int id;                          /* 0 to 31: permanent position in the slot, never reorder. 32 to 63: scenery,
                                      * without guests, flags and a reward, and nothing of it is saved */
    const char *tick, *stage, *area;
    const struct Guest *guests;      /* lists end in {0} */
    const struct Point *points;
    int (*available)(void);          /* at the start; required for additional area packages */
    const char *world;               /* optional XML row if not already a member */
    const char *after;               /* extra lines in the new room */
    int (*prepare)(void);            /* set up the room and check what it needs */
    const struct Back *back;         /* fixed fallback if the room fails to load */
    void (*escape)(void);            /* a choice of exits or a delayed fallback */
    const struct OldDoor *old_door;  /* show the old way when leaving an unfinished room */
    void (*begin)(void), (*step)(void);
    void (*death)(int last, const void *death);
    void (*leaves)(const char *area, const char *start);
    const char *flags[3];            /* private substitutes for saved room flags */
    const char *filter;              /* filter for the script of its own area */
    const char *riddles[8];          /* ground-b: area flag restored for each solved bit with a name */
    int (*open_riddle)(void);        /* true until the riddle is finished */
    int (*when)(void);               /* apply only on this route into the area */
};
struct Door {
    const struct Place *place;
    const char *area, *filter, *after;
    _Alignas(16) char instead[32], redirect[32]; /* original target and name of the redirected exit */
    int keep_signal, decoration;
    const struct Point *points;
    int (*when)(void);               /* route from the original area */
    int (*prepare)(void);            /* set up the entrance and check what it needs */
};
extern const struct Door *const doors[];
enum { DOOR_COUNT = 0
#define DOOR(name) + 1
#include "doors.h"
#undef DOOR
};
int door_here(const struct Door *d, const char *area);
int prepare_door(const struct Door *d);
void entrance_ready(const struct Place *p);
void door_lines(const char *area, struct AreaLines *lines);
const char *area_before(void);       /* the area that the hero was in before this one, in the same visit; empty at its beginning */
/* Saved completions and pickup releases. Keep every bit at its original position. */
enum {
    REWARD_CREW = 0, REWARD_WHEEL = 1, REWARD_HARBOUR = 2, REWARD_VILLAGE = 3,
    REWARD_TUNNEL = 4, REWARD_TANK = 5, REWARD_BATH = 6,
    REWARD_FACTORY_WEST = 7, REWARD_FACTORY_EAST = 8
};
int grant_mark(int reward);
/* What is said only once in a story: one saved bit each. A number that was given out stays. */
enum { HEARD_ENERGY, HEARD_567, HEARD_BOOK, HEARD_PILOT, HEARD_RESULT, HEARD_THANKS, HEARD_STUDIO };
int heard(int n);
void hear(int n);
int solved(const struct Place *p, int n);
void solve(const struct Place *p, int n);
int at_start(const struct Place *p);
extern const struct Place *const places[];
int enabled(const struct Place *p);
int configured(const struct Place *p); /* startup tables only, before choosing a story */
AE3_C int our_story(void);
u32 story_number(void);
int menu_available(void);
void log_inactive_doors(const char *area);
int guest_run(void);                  /* Time Attack and Free Play use the original catch rules. */
int story_mode(void);                /* the story, and not a lesson, a time trial, Free Play, Survival or a demo */
int playable(void);                  /* and the lists of the game have taken our places */
int discovered(const struct Place *p);
int counts(const struct Place *p, int number); /* caught, or available in this mode */
int unbuilt(const struct Place *p);  /* it could not be built this time */
int is_here(const struct Place *p, const char *area);
static inline int in_play(const struct Place *p)
{
    return is_here(p, func_00207F78()) && playable() && !unbuilt(p);
}
int brings_area(const struct Place *p); /* of several places in one additional area, the first */
void close_place(const struct Place *p, const char *why);
s32 *place_flags(const struct Place *p); /* the three saved numbers of a place, for a piece without room flags */
void note_ordinary(const char *area);
void prepare_words(void);
void supply_missing_words(void);
int has_words(int number);           /* in the texts of this area; without a name the game stops at the catch */
const char *caption(int number);     /* what is said in a recording, in the language of the game */
int placed(const char *name);
int model_exists(const char *name);
int motion_exists(const char *name);
void waiting_motions(const char *name, int number, const char *first, const char *second);
void check_world(void);
void map_ready(int ok);
void choose_guest_lists(void);
struct GuestMap {
    const char *stage;
    unsigned after[PLACE_LIMIT]; /* number of original rows through this area */
    u64 pending;
    unsigned previous_count, previous_used;
    int failed;
};
void begin_guest_map(struct GuestMap *map);
int finish_guest_map(int parsed);
const struct Place *by_area(const char *area); /* only the first: see EACH_IN */
struct Profile *profile_of(const char *name); /* in the table of this area, or zero */
const struct Guest *by_number(int number, const struct Place **place);
void name32(char *target, const char *text);
int number_of(const char *saved_value);
void copy_bytes(void *to, const void *from, u32 count);
#endif
