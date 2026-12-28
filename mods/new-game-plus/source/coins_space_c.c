#define AE3_EXACT /* chipItems_drop takes two vectors in whole registers. */
#include "ae3_mod.h"

extern u8 *D_006478D0; /* chipItemManager */
extern void func_00207650(s32, u128, u128, s32, s32, s32, f32);
extern void func_002078D8(const char *);
typedef union { f32 v[4]; u128 word; } Vector;

/* grant_mark has already paid the full hundred. Ten moving ten-chip models
 * mark the actual catch even on a last catch, without ten extra pickups.
 * Use the ordinary pool and respect its free slots and dropped-item limit. */
void crew_coins(const f32 *at)
{
    u8 *pool = D_006478D0;
    if (!pool) return;
    static const _Alignas(16) char chime[32] = "COM2_SYS_Chip_Get";
    Vector p = {{at[0], at[1] + 4, at[2], 1}};
    Vector up = {{0, 1, 0, 0}};
    s32 first = *(s32 *)(pool + 0x7c);
    func_00207650(0, p.word, up.word, 2, 10, -320, 1000000.0f);
    u8 *chips = *(u8 **)(pool + 0x74);
    s16 *used = *(s16 **)(pool + 0x78);
    s32 last = *(s32 *)(pool + 0x7c);
    for (s32 i = first; i < last; ++i) {
        u8 *chip = chips + 0x180 * used[i];
        *(f32 *)(chip + 0x158) = 0.95f;
    }
    func_002078D8(chime);
}
