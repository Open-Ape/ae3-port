/* Small things that the makers had begun: tick "world". Each is a place of its own, so what cannot be built costs only itself. */
#define AE3_EXACT /* Scene_addTextureScroll takes two vectors in whole registers. */
#include "world.h"
#include "rest.h"
#include "borrow.h"

/* The model constructor assumes that its lookup succeeded. So ask for both before a single line is changed. */
int fits(const char *model, const char *motion)
{
    if (func_0036EED0() < 256 * 1024 || !model_exists(model)) return 0;
    if (!motion || motion_exists(motion)) return 1;
    ae3_log("Missing motion %s.", motion);
    return 0;
}

/* The Japanese scripts build the fountain and the fireworks themselves. */
int not_japan(void) { return ae3_disc() != AE3_JP; }

static int fountain_ready(void) { return placed("water_boy") && fits("a_cas_b_shicco", "a_cas_b_shicco_move"); }
const struct Place fountain = {
    .id = fountain_id, .tick = "world", .stage = "castle", .area = "castle_b", .available = not_japan, .prepare = fountain_ready,
    .after = "new_ent('RangeSwitch',{name='shicco_cas_b',tag_name='water_boy',model_name='a_cas_b_shicco',anim_name='a_cas_b_shicco_move'})"
};

/* Five ordinary chips behind each arrow, on the line on which a car flies that came straight along the road (trace in tests/second.py). */
#define CHIP(id, a, b, c) {.name="item_ngp" #id, .x=a, .y=b, .z=c, .lines={"chip1"}}
static const struct Point road[] = {
    CHIP(11,199,14,-27), CHIP(12,165,14,-27), CHIP(13,134,14,-27), CHIP(14,107,14,-27), CHIP(15,84,14,-27),
    CHIP(21,842,121,876), CHIP(22,833,117,846), CHIP(23,825,113,817), CHIP(24,817,109,787), CHIP(25,809,104,758),
    CHIP(31,-1162,95,452), CHIP(32,-1163,93,487), CHIP(33,-1163,90,522), CHIP(34,-1164,86,556), CHIP(35,-1164,80,591),
    {0}
};
#undef CHIP
/* The arrows themselves live at the bay. */
static int arrows_here(const char *area) { return is_here(&arrows, area); }
const struct Source plates = {
    arrows_here, NULL, &arrows,
    "/stage/bay_b/bg.pck.sz", "/stage/bay_b/bg.pck", "/stage/bay_b", "bg", 4, 5300000,
    {{"f_sw_dashboard01", "tm2", 22624}, {"f_sw_dashboard02", "tm2", 22624},
     {"sw_dashboard", "i3r prio=1000 start=0 end=10000", 6915}, {"sw_dashboard_sortOff__sw_dashboard01_1", "cts", 96}}, .keep = 1
};
/* The game reads scrolls only in the current area's own packages. The
 * scene copies the names, resolves each instance on update and owns the
 * animation until it removes that model. */
extern void *func_00281870(void);                         /* getSceneManager */
extern void *func_0028197C(void *, const char *);         /* SceneManager_find */
extern void func_002814A0(void *, const char *, const char *, const char *, s32, u128, u128); /* Scene_addTextureScroll */
struct Scroll {
    char model[32], material[32];
    s32 unused, layer, reserved[2];
    f32 u, v, du, dv;
};
_Static_assert(sizeof(struct Scroll) == 96, "cts entry");
typedef union { f32 xyzw[4]; u128 word; } Vector;

static void light_arrows(void)
{
    _Alignas(16) static const char scene_name[32] = "default";
    _Alignas(16) static const char models[][32] = {"sw_dashboard", "sw_dashboard_1", "sw_dashboard_2"};
    const struct Scroll *s = borrowed_part(&plates, "cts", sizeof *s);
    if (!s || !same(s->model, models[0])) return;
    void *scene = func_0028197C(func_00281870(), scene_name);
    if (!scene) return;
    Vector offset = {{s->u, s->v}}, speed = {{s->du, s->dv}};
    for (unsigned i = 0; i < COUNT(models); ++i)
        func_002814A0(scene, models[i], models[i], s->material, s->layer, offset.word, speed.word);
}

static int arrows_ready(void)
{
    char tag[] = "dash1_cty_a", box[] = "dashbox1";
    if (!is_borrowed(&plates) || !fits("sw_dashboard", NULL)) return 0;
    for (char i = '1'; i <= '3'; ++i) {
        tag[4] = box[7] = i;
        if (!placed(tag) || !placed(box)) return 0;
    }
    light_arrows();
    return 1;
}
const struct Place arrows = {
    .id = arrows_id, .tick = "world", .stage = "ciscocity", .area = "ciscocity_a", .points = road, .prepare = arrows_ready,
    .after = "for i=1,3 do local tag='dash'..i..'_cty_a'\n"
             "  new_ent('RangeSwitch',{name=tag,tag_name=tag,box_name='dashbox'..i,class_name='jumpzone'})\n"
             "  new_ent('Enviroment',{name='plate'..i..'_cty_a',tag_name=tag,model_name='sw_dashboard',class_name='none'})\n"
             "end"
};

/* Mark the centre of the run-up. The ramp at jump1 still owns the launch. */
static const struct Point run_up[] = {
    {.name="ngp_bay_arrow", .x=1760, .y=84.8f, .z=-1170, .width=1, .height=1, .depth=1,
     .rotation={0, 0.7071068f, 0, 0.7071068f}},
    {0}
};
static int ramp_ready(void)
{
    return placed("jump1") && placed("ngp_bay_arrow") && fits("sw_dashboard", NULL);
}
const struct Place bay_jump = {
    .id = bay_jump_id, .tick = "world", .stage = "bay", .area = "bay_b", .points = run_up, .prepare = ramp_ready,
    .after = "new_ent('Enviroment',{name='plate_bay_b',tag_name='ngp_bay_arrow',model_name='sw_dashboard',class_name='none'})"
};

static int lamps_ready(void) { return fits("hikari", NULL); }
const struct Place lamps = {
    .id = lamps_id, .tick = "world", .stage = "halloween", .area = "halloween_b", .prepare = lamps_ready,
    .after = "new_ent('Enviroment',{name='hikari',model_name='hikari',class_name='none'})"
};

/* The old kite and its rope go only when the new ones fit. */
static int kite_ready(void) { return placed("tako_edo_d") && placed("rope2_s_edo_d") && fits("a_edo_d_tako", NULL); }
const struct Place kite = {
    .id = kite_id, .tick = "world", .stage = "edotown", .area = "edotown_d", .prepare = kite_ready,
    .filter = "return function(k,t) return t.name~='tako_edo_d' and t.name~='rope2_edo_d' end",
    .after = "new_ent('RangeSwitch',{name='tako_edo_d',tag_name='tako_edo_d',model_name='a_edo_d_tako',class_name='kite'})\n"
             "new_ent('Rope',{name='rope2_edo_d',tag_start='rope2_s_edo_d',tag_end='tako_edo_d',target_kite='tako_edo_d',\n"
             "  velocity_friction=0.97,spring_constant=100,flg_runtime=true,center_down=10,imm_kick=true,adj_z_rot=3.03})"
};

static int stars_ready(void) { return (u8)func_00236908() && placed("kusari") && fits("heaven_d_kusari", NULL); }
const struct Place stars = {
    .id = stars_id, .tick = "world", .stage = "heaven", .area = "heaven_e", .prepare = stars_ready,
    .after = "new_ent('Enviroment',{name='kusari',tag_name='kusari',model_name='heaven_d_kusari',class_name='none'})"
};

/* The two fans stand where the makers' places are, at the head of the two winds that blow in the finished game too. Scenery: they push nobody. */
static int fans_ready(void)
{
    return placed("fan1") && placed("fan2") && model_exists("a_ice_b_fan");
}

const struct Place fans = {
    .id = fans_id, .tick = "world", .stage = "iceland", .area = "iceland_b", .prepare = fans_ready,
    .after = "for i=1,2 do local fan='fan'..i\n"
             " new_ent('Enviroment',{name=fan,tag_name=fan,model_name='a_ice_b_fan',anim_name='a_ice_b_fan_anim',class_name='none'})\n"
             "end"
};

/* Mesal Gear keeps the story while playing its own game. The light is
 * independent of the forest visitors, including in Free Play. */
void rest_area_lines(const char *area, struct AreaLines *lines)
{
    /* The cabinet stays fixed. Breakable loops the reels until the normal hit breaks it. */
    if (same(area, "plane_c") && world_enabled() && playable() && fits("a_pla_c_slot", "a_pla_c_slot_anim"))
        area_part(lines)->filter =
            "return function(k,t)\n"
            "  if k=='Breakable' and t.model_name=='a_pla_c_slot' and not t.anim then t.anim='a_pla_c_slot_anim' end\n"
            "  return true\n"
            "end";
    if (same(area, "castle_b") && world_enabled())
        costume_for_ball();
    if (same(area, "studio_g") && world_enabled() && placed("globe") && fits("a_cty_e_globe_mini", NULL))
        area_part(lines)->after =
            "new_ent('Enviroment',{name='desk_globe',tag_name='globe',model_name='a_cty_e_globe_mini',class_name='none'})";
    if (same(area, "mgs2_a") && not_japan() && ae3_setting("world") && our_story() &&
        placed("ev_door") && fits("a_mgs_evdoor", "a_mgs_evdoor_open")) {
        area_part(lines)->after =
            "new_ent('RangeSwitch',{name='evdoor_mgs2_a',tag_name='ev_door',model_name='a_mgs_evdoor',\n"
            "  anim_name='a_mgs_evdoor_open',anim_behavior='ValueTrip',watch_value_anim='evdoor_val',speed_ratio=2})";
    }
    if (same(area, "woods_a") && rest_enabled("sunlight") && fits("wod_a_komorebi01", NULL))
        area_part(lines)->after =
            "new_ent('Enviroment',{name='komorebi',model_name='wod_a_komorebi01',class_name='none'})";
}
