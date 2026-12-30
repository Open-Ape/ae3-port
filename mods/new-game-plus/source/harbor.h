#ifndef HARBOR_H
#define HARBOR_H
#include "ground.h"
#include "scene.h"
extern const struct Place harbour;
extern const struct Point harbor_points[];
extern const char moving_floors[], dry_route[], cannon_lines[];
#define GUNNER 102
#define CAPTAIN 509
#define CAUGHT(n) (D_00649910[0xcc+(n)]!=0)
void harbor_reset(void);
void harbor_gate_step(void);
void harbor_clock(u8 *body);
#endif
