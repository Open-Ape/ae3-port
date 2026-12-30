#ifndef NGP_BORROW_H
#define NGP_BORROW_H
#include "ground.h"

/* Things that one of our areas needs from another folder of the player's own disc. The package of that folder is read before the
 * files of the area. Only the named things are kept, until the area ends, and no file is written.
 * The row stands beside what needs it, and borrow.c has the list of all. */
struct Part {
    const char *name, *type;         /* a type with a * at its end: whatever else stands there */
    u32 size;                        /* zero: it differs from disc to disc */
    const char *as;                  /* its name here, if another one is asked for */
};
struct Source {
    int (*wanted)(const char *area);
    int (*there)(void);              /* optional check for resources already registered, such as the blue phone */
    const struct Place *needs;       /* cannot be built without it, or zero */
    const char *path, *unpacked, *directory, *file;
    u32 count;
    s32 space;                       /* free bytes without which nothing is tried */
    struct Part parts[43];
    int keep;                        /* for an area that is entered all the time: read once, and kept outside the memory of the game */
};
extern const struct Source charger_crank;
extern const struct Source captain_signal, pirate_blade, shovel;
extern const struct Source director;
extern const struct Source dress, dance, film_crew, audience_clothes, plates, blue_phone, tank_vehicle, tank_gate, hero_wheel, hero_crank,
                           twins_light, twins_goods, bath_machine, factory_machine;
int can_borrow(const struct Source *source);  /* there is such a file */
void give_back(const struct Source *source);
int is_borrowed(const struct Source *source);
const void *borrowed_part(const struct Source *source, const char *type, u32 size);
void *file_in(const char *directory, const char *suffix, const char *file, s32 *size); /* one that is loaded, or zero */
#endif
