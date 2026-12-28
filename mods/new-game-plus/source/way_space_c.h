#ifndef NGP_WAY_SPACE_C_H
#define NGP_WAY_SPACE_C_H
#include "ground.h"
extern const struct Place hall;
extern const struct Door hall_door;
void hall_begin(void);
void floor_begin(void); /* look-floor */
void hall_step(void);
void hall_death(int last, const void *death);
extern const struct OldDoor ring_door;
int hall_unfinished(void);
#endif
