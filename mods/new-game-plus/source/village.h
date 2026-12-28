#ifndef AE3_VILLAGE_H
#define AE3_VILLAGE_H
#include "ground.h"

extern const struct Place palace;
void telescope_step(void);
extern const struct Door asia_raft;
extern const char village_filter[];
extern s32 func_0036EEBC(void); /* MemoryManager_getFreeBytes */

struct VillageActions {
    u32 names, strings, edges, links, count, offsets[11];
    struct Action row[9];
    char words[20][32];
    u16 next[8];
    struct Action dive, lift;
};
_Static_assert(sizeof(struct VillageActions)==1600, "asia_c actions");

int hut_ready(void);
void hut_actions(struct VillageActions *scene);
#endif
