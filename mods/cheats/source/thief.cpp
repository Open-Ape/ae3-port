#define AE3_EXACT
#include "ae3_mod.h"

// The thief takes a life directly, without PlayerStatus_addLives. Its other two targets are coins and costume energy.
struct Theft { u8 before[0x738]; s32 kind; };

AE3_WRAP(void, func_00191860, (void *state, s128 pos, s128 dir, s32 value, u8 apply))
{
    if (apply && static_cast<Theft *>(state)->kind == 2 && ae3_setting("lives"))
        return;
    AE3_NEXT(func_00191860)(state, pos, dir, value, apply);
}
