#ifndef NGP_WORLD_H
#define NGP_WORLD_H
#include "ground.h"

/* The tick "world" where there is no place of the ground to ask: in the title, before an area is read, and in the hub's menus. */
static inline int world_enabled(void) { return ae3_setting("world") && story_mode(); }
int fits(const char *model, const char *motion); /* both are loaded, and there is some room */
int not_japan(void);
void costume_for_ball(void);
extern const struct Place ball, arrows;
#endif
