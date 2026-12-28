#ifndef NGP_BLOCK_H
#define NGP_BLOCK_H
#include "ground.h"

/* Only the ground's visit and stage hooks and the block's accessors share this. */
struct Marks {
    u8 version, disc, reserved, brought_monkey;
    u32 found, reserved_reward;
    s32 flags[SAVED_PLACES][3];
    u32 rewards, heard;
    u8 solved[SAVED_PLACES];
};
extern struct Marks marks, before;
void pay_chips(int coins, int chime); /* look-read: include the counter */
void reset_block(void);
u32 marked_story(void);
void mark_story(void);
void load_block(s32 slot);
void save_block(s32 slot);
#endif
