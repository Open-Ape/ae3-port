#include "block.h"
#include "tank.h"

int tank_story(void)
{
    /* During entry the live room name is still empty. The entrance
     * determines which version of the field to set up in every round. */
    return enabled(&tank) && (playable() || guest_run());
}

enum { TRAIL = 7 };                  /* the row of the first coin of the trail */
static struct Point points[] = {
    {.name="ngp_tank_start", .x=200, .y=-2, .z=235, .rotation={0,.99756f,0,.06976f}},
    {.name="ngp_tank_back", .x=200, .y=10, .z=272, .shape=1, .width=40, .height=40, .depth=20},
    {.name="ngp_tank_tel", .x=185, .y=-6.5f, .z=245}, /* a blue phone: call_sites.c */
    /* Exact positions and facing of the four kabe. The model is 65 wide, the
     * posts 52 apart. Keep the originals intact for the secret route. */
#define POST(N,X,Y,Z) {.name="ngp_post" #N,.x=X,.y=Y,.z=Z,.rotation={0,.3826834f,0,.9238795f}, \
                        .width=.8f,.height=.8f,.depth=.8f}
    POST(7, -409.60849f,54.75f,-388.233f),
    POST(8, -372.8389f,55.75f,-425.00259f),
    POST(17,-409.60849f,106.75f,-388.233f),
    POST(18,-372.8389f,107.75f,-425.00259f),
#undef POST
    /* The way up to the gate begins out of sight in the west. Ten of the
     * thirty coins lead there, from where the gate first shows over the
     * snow to the last bend. The first has no name yet and ends the list. */
#define COIN(NAME,X,Y,Z) {.name=NAME,.x=X,.y=Y,.z=Z,.lines={"chip1"}}
    [TRAIL] = COIN("", -30,5,36),
    COIN("item_ngp_1",-100, 19,   8), COIN("item_ngp_2",-170, -5, -24), COIN("item_ngp_3",-240, -1, -58),
    COIN("item_ngp_4",-306,  5, -90), COIN("item_ngp_5",-366,  3,-126), COIN("item_ngp_6",-357, 11,-176),
    COIN("item_ngp_7",-334, 26,-236), COIN("item_ngp_8",-311, 35,-315), COIN("item_ngp_9",-290, 43,-392),
#undef COIN
    {0}
};
/* Only for the drive. The secret route visits this area on foot. */
void tank_trail(int on) { name32(points[TRAIL].name, on ? "item_ngp_0" : ""); }

static int ready(void)
{
    tank_enter();
    if (!tank_loaded() || func_0036EED0() < 1048576) return 0;
    static const char *const models[] = {"tank","twall1","twall2","twall_p0","twall_p1","twall_p2","a_snw_d_box"};
    static const char *const tags[] = {"ngp_tank_start","ngp_tank_back","tag_tank_d0","revive_d00",
        "player_default","seek_DtoC","load_DtoF","seek_DtoF","snw_tank_kabe7","snw_tank_kabe8","snw_tank_kabe17","snw_tank_kabe18",
        "ngp_post7","ngp_post8","ngp_post17","ngp_post18","fubuki_range",
        "box1","box4","box5","box6","box7","box8","box10","box12","box13","box14"};
    for (u32 i=0;i<COUNT(models);++i) if (!model_exists(models[i])) return 0;
    for (u32 i=0;i<COUNT(tags);++i) if (!placed(tags[i])) return 0;
    ae3_log("Tank: models ready, largest %d", func_0036EED0());
    return 1;
}

/* The village leads to the drive. The secret door via snowfesta_g
 * keeps the original monkey and both exits. A revive can use the same
 * tag on either route, so keep the origin recorded at the last crossing. */
static int from_village(void) { return tank_story() && same(area_before(), "snowfesta_c"); }

static int tank_unfinished(void)
{
    return !solved(&tank,0);
}

const struct Place tank = {
    .open_riddle = tank_unfinished,
    .id = tank_id, .tick="battles", .stage="snowfesta", .area="snowfesta_d",
    .points=points, .prepare=ready, .back = &(const struct Back){"snowfesta_f", "player_f"},
    .old_door=&tank_door, .begin=tank_begin, .step=tank_step, .death=tank_death, .leaves=tank_leaves,
    .flags={"enter_snowfesta_d"}, .when=from_village,
    .filter="return function(k) return k~='Monkey' and k~='ChangeArea' and k~='ReviveEx' end",
    .after=tank_lines
};
