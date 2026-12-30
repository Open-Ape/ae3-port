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
static int opportunity;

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
           placed("player_gallery");
}

static int entrance(void)
{
    int opened = landing();
    opportunity = opened && !solved(&twins,0);
    return opened;
}

/* The first step inside the light is enough. Leave it to rearm it, even
 * if the game brings the hero back to the same place with the stick held.
 * ChangeArea still performs the transfer and checks the actor on contact. */
static int inside[2];
void twins_crossed(const char *area, const char *start)
{
    (void)start;
    if (!enabled(&twins)) return;
    const char *here = func_00207F78();
    if (same(here, "travel_a") && same(area, "travel_c")) inside[0] = 1;
    if (same(here, "travel_c") && same(area, "travel_a")) inside[1] = 1;
}

static int crossing(int upstairs)
{
    const u8 *player = func_00221644();
    if (!player || !all_running(func_0020B288()) || *func_004D60D0() || !playable()) return 0;
    const f32 *pos = (const f32 *)(player+0x30);
    f32 x = pos[0] - (upstairs ? 0 : 62), z = pos[2] - (upstairs ? 78 : -14);
    if (x*x + z*z > 8*8) {
        inside[upstairs] = 0;
        return 0;
    }
    return !inside[upstairs] && hero_walks(player);
}

AE3_WRAP(void, func_005D041C, (u8 *self)) /* ControllerEntity_update */
{
    AE3_NEXT(func_005D041C)(self);
    const char *name = (const char *)self + 0x10;
    int upstairs = same(name, "twins_down");
    if ((!upstairs && !same(name, "twins_hold")) || !enabled(&twins)) return;
    self[0x5c] = self[0x6c] = crossing(upstairs);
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
    .place=&twins, .area="travel_a", .prepare=lit, .decoration=1,
    .after = "new_ent('RangeSwitch',{name='twins_light',tag_name='twins_pad',model_name='a_eff_wa',anim_name='a_eff_wa_anim'})\n"
};

static int near_pad(void)
{
    const u8 *table = func_0020B288(), *player = func_00221644();
    if (!player || !all_running(table) ||
        *func_004D60D0() || func_0035E55C(0) || D_006496F8.pressed) return 0;
    if (!hero_walks(player)) return 0;
    const f32 *pos = (const f32 *)(player+0x30);
    f32 x=pos[0]-62, z=pos[2]+14;
    return x*x+z*z < 1600;
}

/* Europe supplies the voice. The US recording has words but lacks line breaks. */
static const _Alignas(16) char words_file[32] = "ngp_twins";
static const char *words(void) { return ae3_disc() != AE3_JP ? words_file : "area"; }
void twins_game_hint(const char *area); /* shelves_travel_c.c */
void twins_texts(const char *area) /* hooks.c: the texts of this area are there, or they go (NULL) */
{
    twins_game_hint(area);
    if (!area) {
        opportunity = 0;
        if (ae3_disc() != AE3_JP) own_words_go(words_file);
    } else if (ae3_disc() != AE3_JP && opportunity && same(area, "travel_a")) {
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
    return 1;
}
