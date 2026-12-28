#ifndef NGP_TUNNEL_H
#define NGP_TUNNEL_H
#include "ground.h"
extern const struct Place tunnel;
enum { crossed = 0 };
int tunnel_came_from_factory(void);
int tunnel_door_ready(void);
const void *tunnel_actions(const void *file);
const char *tunnel_light(const char *name);
void tunnel_spark(void);
void tunnel_switched(const char *name);
#endif
