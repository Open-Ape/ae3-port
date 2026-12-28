#include "way_space_c.h"

/* The disc already counts the scientist's feet. At side 2 the plate is
 * down, but the blue lid is down too and the stock controller disables
 * the target. Reverse just the outgoing trigger, leaving the native feet,
 * two animations, sensor messages, button, camera and tubes intact. */
AE3_WRAP(void, func_005E950C, (u8 *mat)) /* MatTriggerEntity_update */
{
    AE3_NEXT(func_005E950C)(mat);
    if (!in_play(&hall) || !same((const char *)mat + 0x10, "sw_mat1_spc_c")) return;

    /* The original 0.2 s debounce and time on each side are measured
     * in game seconds. The run of 45 units and the swing alone take 0.9 s of
     * a hero who does not hesitate. look-hall: leave time to see it, too.
     * PreDraw publishes next (+0x6c) at the beginning of the next field. */
    s32 side = *(s32 *)(mat + 0x10c);
    f32 elapsed = *(f32 *)(mat + 0x200);
    mat[0x6c] = !(side == 2 || (side == 1 && elapsed < 2));
}
