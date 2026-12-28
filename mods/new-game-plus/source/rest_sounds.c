#include "rest.h"
#include "world.h"

struct Sound {
    const char *request;
    _Alignas(16) char recorded[32];
    int studio, reported;
};
static struct Sound fixes[] = {
    {"TP_robo_boost_meter_normal", "TP_robo_boost_meter_nomal", 0, 0},
    {"COM2_Saru_Missie_Flying", "COM2_Saru_Missile_Flying", 0, 0},
    {"COM2_Jump_JumpOut", "COM2_Water_JumpOut", 0, 0},
    {"st_dor_heavy_iron_open", "st_dor_heavy_iorn_open", 1, 0},
    {"st_dor_heavy_iron_close", "st_dor_heavy_iorn_close", 1, 0},
};

/* Try the game's spelling in every bank first. The normal search also
 * selects the bank that owns the row. Names are two aligned quadwords. */
AE3_WRAP(s32, func_0035B010, (void *manager, const void *name)) /* SoundEffectManager_findRow */
{
    s32 row = AE3_NEXT(func_0035B010)(manager, name);
    if (row || !name)
        return row;
    for (u32 i = 0; i < COUNT(fixes); ++i) {
        struct Sound *fix = &fixes[i];
        if (!same(name, fix->request))
            continue;
        if (fix->studio ? !same(func_00207F78(), "studio_f") || !world_enabled() : !rest_enabled("sounds"))
            return 0;
        row = AE3_NEXT(func_0035B010)(manager, fix->recorded);
        if (row && fix->studio) ae3_log("Home: %s at %u", fix->recorded, ae3_field());
        if (!row && !fix->reported) {
            ae3_log("No %s in the loaded sound banks.", fix->recorded);
            fix->reported = 1;
        }
        return row;
    }
    return 0;
}

struct Counter {
    void *layout;
    u8 leaving, rising, gap[10];
    f32 offsets[6], jumps[4];
    f32 frames, slide, limit;
    s32 shown;
    s8 chip, times, digits[4];
};
_Static_assert(__builtin_offsetof(struct Counter, offsets) == 0x10 &&
               __builtin_offsetof(struct Counter, digits) == 0x4A, "Gotcha Coin counter");
extern void func_0038EC34(void *layout, s32 part, f32 x, f32 y); /* Layout_setPictureOffset */

AE3_WRAP(void, func_002AC5E0, (struct Counter *counter)) /* ChipCounter_draw */
{
    AE3_NEXT(func_002AC5E0)(counter);
    /* During the slide the last digit borrows the third one's height. Keep its own bounce. */
    if (counter->shown >= 1000 && counter->offsets[4] != counter->offsets[5] &&
        rest_enabled("sounds")) {
        f32 jump = counter->rising ? counter->jumps[3] : -counter->jumps[3];
        func_0038EC34(counter->layout, counter->digits[3], 0.0f, counter->offsets[5] - jump * 0.03f);
    }
}
