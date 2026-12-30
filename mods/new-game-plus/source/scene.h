#ifndef NGP_SCENE_H
#define NGP_SCENE_H
#include "ae3_mod.h"
/* The camera stands at eye and looks at target for some seconds. The game goes on. A film or another area ends it. */
void look(const f32 eye[3], const f32 target[3], f32 seconds);
f32 raft_dip(const f32 *aim);
void reset_return(void);
void remember_return(const char *area, const char *start);
void show_return(void);
#endif
