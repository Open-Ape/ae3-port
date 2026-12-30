#ifndef AE3_VILLAGE_H
#define AE3_VILLAGE_H
#include "ground.h"

/* Just beyond the shoulders at the head end of asi_c_base_001. */
#define SAND_X (-348.61f)
#define SAND_HEIGHT .3f
#define SAND_NECK (-343.89f)
#define SAND_Z (SAND_NECK - 2.65f) /* room for his feet as he stands up */
extern const struct Place palace;
void telescope_step(void);
extern const struct Door asia_raft;
void raft_begin(void);
void raft_step(void);
void raft_death(int last, const void *death);
void raft_leaves(const char *area, const char *start);
void raft_village(void);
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
int chairs_ready(void);
void beach_sight(struct Profile *profile, f32 range);
void sand_ready(struct Profile *profile);
const void *sand_actions(const struct VillageActions *scene);
void hut_actions(struct VillageActions *scene);
#endif
