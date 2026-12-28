#include "twins.h"
#include "borrow.h"
#include "own_words.h"

extern s32 func_00221768(void);                   /* story_getStageNumber */
extern s32 func_00290EC4(const char *);           /* findStageNumber */

/* The makers' ring of light lies in the package of the room. */
static int progress(void);
static int wanted(const char *area) { return enabled(&twins) && same(area, "travel_a") && progress(); }
const struct Source twins_light = {
    wanted, NULL, NULL, "/stage/travel_c/bg.pck.sz", "/stage/travel_c/bg.pck", "/stage/travel_c", "bg", 3, 5600000, {
        {"i_b_wh_waku", "tm2", 8320}, {"a_eff_wa", "i3r *", 40037}, {"a_eff_wa_anim", "i3m", 4368}
    }, .keep = 1
};
static f32 still, last_x, last_z;
static int need_distance, opportunity;

/* from the first return after Seaside */
static int progress(void)
{
    static const _Alignas(16) char first[32] = "woods";
    int index = func_00290EC4(first);
    return index >= 0 && func_00221768() >= index;
}

static int landing(void)
{
    return progress() && placed("twins_box") && placed("twins_pad") &&
           placed("player_gallery") && placed("player_theater");
}

static int entrance(void)
{
    still = 0;
    int opened = landing();
    opportunity = opened && !solved(&twins,0);
    return opened;
}

static int hold(void)
{
    const u8 *player = func_00221644(), *table = func_0020B288();
    if (!player || !all_running(table) ||
        *func_004D60D0() || !playable()) return 0;
    const u8 *body = hero_body(player);
    if (!hero_free(body)) return 0;
    const f32 *pos = (const f32 *)(player+0x30);
    f32 x = pos[0]-62, z = pos[2]+14;
    if (x*x + z*z >= 900) need_distance = 0;
    if (need_distance || x < -8 || x > 8 || z < -8 || z > 8 || pos[1] < -1 || pos[1] > 3 ||
        D_006496F8.x || D_006496F8.y || hero_action(body) != 14) return 0;
    /* The controller stops in a menu. Its own updates already reset still on
     * every interrupted hold, regardless of how many fields the host draws. */
    if (x != last_x || z != last_z) still = 0;
    last_x = x;
    last_z = z;
    return 1;
}

/* Only this Controller's TriggerPart belongs to us. ChangeArea handles the
 * actual touch. Its onTouch queries the trigger even for a preload. */
AE3_WRAP(void, func_005D041C, (u8 *self))
{
    AE3_NEXT(func_005D041C)(self);
    if (!same((const char *)self+0x10, "twins_hold") || !enabled(&twins)) return;
    if (hold()) still += D_00635488;
    else still = 0;
    self[0x5c] = self[0x6c] = still >= 0.7f;
    if (self[0x5c]) need_distance = 1;
}

static const struct Point ring[] = {
    {.name="twins_box", .x=62, .y=15, .z=-14, .width=16, .height=30, .depth=16, .shape=1},
    {.name="twins_pad", .x=62, .y=1, .z=-14, .width=1, .height=1, .depth=1},
    {0}
};
const struct Door twins_door = {
    .place=&twins, .area="travel_a",
    .points=ring, .prepare=entrance,
    .after =
        "new_ent('Controller',{name='twins_hold'})\n"
        "new_ent('ChangeArea',{name='twins_up',box_name='twins_box',until_trigger_name='twins_hold',"
            "next_area_name='travel_c',next_spawn_name='player_default'})\n"
};
/* a row of its own: without the light the way up is there all the same */
static int lit(void)
{
    static const _Alignas(16) char motion[32] = "a_eff_wa_anim";
    return landing() && is_borrowed(&twins_light) && model_exists("a_eff_wa") && func_0031B7BC(motion) >= 0;
}
const struct Door twins_ring = {
    .place=&twins, .area="travel_a", .prepare=lit,
    .after = "new_ent('RangeSwitch',{name='twins_light',tag_name='twins_pad',model_name='a_eff_wa',anim_name='a_eff_wa_anim'})\n"
};

static int near_pad(void)
{
    const u8 *table = func_0020B288(), *player = func_00221644();
    if (!player || !all_running(table) ||
        *func_004D60D0() || func_0035E55C(0) || D_006496F8.pressed) return 0;
    /* Offer the greeting on approach. Only hold() requires ACTION_STAND. */
    if (!hero_walks(player)) return 0;
    const f32 *pos = (const f32 *)(player+0x30);
    f32 x=pos[0]-62, z=pos[2]+14;
    return x*x+z*z < 1600;
}

/* Europe's five versions have her voice, but only the Japanese words for it. Ours stand in a file of texts of their own. */
static const _Alignas(16) char words_file[32] = "ngp_twins";
static const char *words(void) { return ae3_disc() == AE3_EU ? words_file : "area"; }
void twins_texts(const char *area) /* hooks.c: the texts of this area are there, or they go (NULL) */
{
    if (!area) {
        opportunity = 0;
        if (ae3_disc() == AE3_EU) own_words_go(words_file);
    } else if (ae3_disc() == AE3_EU && opportunity && same(area, "travel_a")) {
        static struct OwnWords own;
        static const struct OwnPage pages[] = {{"c_s07_01", -701}, {"c_s07_02", -702}};
        own_words(&own, words_file, "c_s07", pages, 2);
    }
}

int twins_begin(void)
{
    if (!opportunity || !same(func_00207F78(), "travel_a") || !playable() || !near_pad() ||
        !greet_twins(words())) return 0;
    solve(&twins, 0);
    opportunity = 0;
    still = 0;
    return 1;
}
