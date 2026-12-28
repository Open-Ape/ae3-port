#ifndef NGP_CALLS_H
#define NGP_CALLS_H
#include "ground.h"

/* One row in call_sites.c for each call. Its pages are recordings of the player's own disc, "phone_NNN", with the
 * captions of call_captions.h under the same numbers. girl: what Yumi hears instead, spoken by the other twin. Zero: Aki
 * speaks, the same for both. */
enum { CALL_PAGES = 8 };
struct Call {
    const struct Place *place;       /* its area and its tick */
    const char *at;                  /* the position of the blue phone. None: the call begins by itself */
    int borrow;                      /* this area has no blue phone among its models */
    int once;                        /* zero: the phone speaks as often as it is struck and nothing is saved, like the finished
                                      * ones. Else it is heard once in a story, and then there is no phone any more */
    int (*now)(void);                /* asked when the area is built. None: always */
    int (*begins)(const f32 *hero);  /* a call without a phone: he is where it begins */
    struct { int boy, girl; } pages[CALL_PAGES];
    const char *text, *from;         /* instead of pages: a call that is finished, but for another area. Its name in the texts of that
                                      * area, without b_ and g_ */
    int *told;                       /* becomes 1 as soon as it was heard to its end, or skipped */
};
enum { ONCE_ENERGY = 1 + HEARD_ENERGY, ONCE_567 = 1 + HEARD_567 };
extern const struct Call call_sites[];
int call_is_for(const struct Call *call, const char *area);
int near(const f32 *at, f32 x, f32 y, f32 z, f32 range);
int call_is_on(void);                        /* no door may ask for the next area now: it would break the call off */

int call_text(const struct Call *call);      /* zero: no words in this language */
const char *call_key(int girl);              /* what the words are called then */
void call_text_add(void);
void call_text_remove(void);
int call_text_ready(const char *key);
const char *call_text_file(const char *file, const char *key);

int call_has_model(void);  /* a blue phone, of the area or borrowed */
#endif
