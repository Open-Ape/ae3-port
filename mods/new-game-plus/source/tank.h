#ifndef NGP_TANK_H
#define NGP_TANK_H
#include "ground.h"
#include "scene.h"
extern const struct Place tank;
int tank_story(void);
int tank_loaded(void);
int tank_files(void);
void tank_begin(void);
void tank_enter(void);
void tank_step(void);
void tank_death(int last, const void *death);
void tank_leaves(const char *area, const char *start);
extern const struct OldDoor tank_door;
void tank_trail(int on);
extern const char tank_lines[];
extern int tank_told;                /* the call beside the tank was heard, in this visit of the stage */
#endif
