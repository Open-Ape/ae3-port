/* The same door takes a winner onward and shows a returning player the old route.
 * Never rewire the two tubes. They also have the destination space_c. */
#include "way_space_c.h"

static const _Alignas(16) char back[32] = "warp_CtoB", robot[32] = "enemy_monkeyrobot";

static int deaths;
static f32 remaining;

void hall_begin(void)
{
    deaths = 0;
    remaining = 200;
    floor_begin(); /* look-floor: the same visit as the retained health */
}

static int inside(void)
{
    return in_play(&hall);
}

int hall_unfinished(void)
{
    return !place_flags(&hall)[2];              /* the button's own gflg_save */
}

void hall_death(int last, const void *death)
{
    (void)death;
    if (!inside()) return;
    ++deaths;
    if (deaths == 2 || last) refuse(&hall);
    ae3_log("Hall death %d, opponent %d, refused %d", deaths, (s32)remaining, refused(&hall));
}

const struct OldDoor ring_door = {
    "space_b", "player_b4", {0, 237, 252}, {0, 219, 394}, .inside = inside, .hold = 1
};

static void remember_damage(void)
{
    u8 *enemy = func_0020B150(robot);
    if (!enemy || *(u32 *)(enemy + 0x4c) >= 2) return;
    /* The enemy's own state begins at +0x70. Zero belongs to its destruction
     * sequence. Its own flag then takes care of the dismounted pilot. */
    f32 *life = (f32 *)(enemy + 0x70 + 0x7bc);
    if (*life > 0 && *life < remaining) remaining = *life;
    else if (*life == 200 && remaining < 200) {
        *life = remaining;
        ae3_log("Hall opponent resumes at %d", (s32)remaining);
    }
}

void hall_step(void)
{
    if (inside()) {
        if (!place_flags(&hall)[1]) remember_damage();
        if (!hall_unfinished()) {
            /* Change the live ChangeArea before the preload sensor can be
             * reached. The game handles its usual preload and destination. */
            u8 *door = func_0020B150(back);
            if (door && same((char *)door + 0x110, "space_b")) {
                name32((char *)door + 0x110, "space_g");
                name32((char *)door + 0x130, "player_g1");
                ae3_log("Hall button, exit to space_g");
            }
        }
    }
}
