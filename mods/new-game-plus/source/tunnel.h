#ifndef NGP_TUNNEL_H
#define NGP_TUNNEL_H
#include "ground.h"
extern const struct Place tunnel;
enum { crossed = 0 };
int tunnel_door_ready(void);
const void *tunnel_actions(const void *file);
const char *tunnel_light(const char *name);
void tunnel_spark(void);
void fans_enter(int reverse);
int fans_locked(void);
void fans_step(const f32 *at);
void tunnel_switched(const char *name);
#endif
