#include "twins.h"

static int available(void) { return ae3_has_file("stage/travel_c/area.luc"); }

/* A single RangeCamera owns the room. Two live RangeCameras can both
 * claim a seam, then the outgoing one restores the player's camera over
 * its successor (VInrangeEffective_onUpdate). Use three fixed mounts. */
/* The station models pivot near their centre. Coordinates of the trial
 * slabs would float over the door and, on the TV side, behind the wall.
 * Keep the groups together on the floor and the writing desk (y 269.2). */
#define DISPLAY(k,x0,y0,z0) {.name="show_" k,.x=x0,.y=y0,.z=z0,.width=1,.height=1,.depth=1}
/* The blue folder stands upright by itself in the station. It leans on nothing here, so it lies on the floor, a little turned. */
#define LYING(k,x0,z0,a,b) {.name="show_" k,.x=x0,.y=256.9f,.z=z0,.width=1,.height=1,.depth=1, \
    .rotation={0.7071f*(b),0.7071f*(a),-0.7071f*(a),0.7071f*(b)}}
static const struct Point room_points[] = {
    DISPLAY("book",-57,260.8f,44),
    DISPLAY("dvd", 15,262,48), DISPLAY("md", 23,263,38), DISPLAY("cd", 18,261.5f,26),
    DISPLAY("file1",-42,257.1f,46), LYING("file2",-40,30, 0.13f,0.991f),
    DISPLAY("file3",-42,256.9f,15), DISPLAY("file4",-42,256.9f,0),
    DISPLAY("zako",-69,271.3f,-9), DISPLAY("diary",-70,273.6f,-21),
    DISPLAY("body",-71,272.6f,-33), DISPLAY("map",-69,273.2f,-47),
    DISPLAY("game1", -5,260.5f,-51), DISPLAY("game2",-19,260.5f,-51),
    DISPLAY("game3",-33,260.5f,-51),
    /* The two rings in tra_c_wa are centred on range_hobby and range_super.
     * The two free-standing lights use range_book and range_record. */
    /* Both lights lead to the same games. One sign in the corner keeps
     * the lettering below the coin count and clear of the gadget icons. */
    DISPLAY("games_label",-43,268,-56),
    DISPLAY("book_label",-71,279,38), DISPLAY("media_label",22,279,0),
    {.name="at_desk", .x=-31, .y=257, .z=-40, .rotation={0,-0.7071f,0,0.7071f}},
    {.name="at_shelf", .x=-50, .y=257, .z=35, .rotation={0,-0.7071f,0,0.7071f}},
    {.name="at_media", .x=1, .y=257, .z=0, .rotation={0,0.7071f,0,0.7071f}},
    {.name="exit_pad", .x=0,.y=256,.z=78,.width=1,.height=1,.depth=1},
    {.name="exit_ring", .x=0,.y=270,.z=78,.width=16,.height=30,.depth=16,.shape=1},
    {.name="twins_room", .x=-21,.y=278,.z=0,.width=180,.height=96,.depth=220,.shape=1},
    {.name="twins_eye", .x=22,.y=314,.z=38,.width=1,.height=1,.depth=1},
    {.name="twins_aim", .x=-22,.y=267,.z=-10,.width=1,.height=1,.depth=1},
    {0}
};
#define VIEWS \
    "new_ent('RangeCamera',{name='twins_cam',class_name='class_default'," \
    "box_name='twins_room',tag_eye='twins_eye',tag_target='twins_aim'," \
    "flg_drag_by_player=false,time_enabled=0.15,time_disabled=0.15})\n"

static int ready(void)
{
    return placed("twins_room") && placed("twins_eye") && placed("twins_aim") &&
           placed("player_default") && placed("exit_pad") && placed("exit_ring");
}

/* Exclude the old standalone book and its switch together. The gallery
 * opens the book in a separate scene after the field has been released.
 * A preload of the station covered the entire room, including the menus. */
static const char filter[] =
    "twins_original=createFeatureLauncher createFeatureLauncher=function(t) if t.name~='sbook' then return twins_original(t) end end\n"
    "return function(k,t)\n"
    " if t.name=='sbook' or t.name=='into_sbook' or t.box_name=='range_hobby' then return false end\n"
    " if k=='ChangeArea' and t.box_name=='load_CtoB' then\n"
    "  t.box_name='exit_ring' t.box_name_preload=nil t.until_trigger_name='twins_down'\n"
    "  t.next_area_name='travel_a' t.next_spawn_name='player_gallery'\n"
    " end return true end";

void twins_crossed(const char *area, const char *start); /* door_travel_a.c */
const struct Place twins = {
    .id = twins_id, .tick = "lost", .stage = "travel", .area = "travel_c",
    .available = available, .points = room_points, .filter = filter,
    .world = "<area bgm=\"o_2\" se=\"none\" frameskip=\"false\" note=\"\" name=\"travel_c\"/>",
    .prepare = ready, .leaves = twins_crossed,
    .back = &(const struct Back){"travel_a", "player_gallery"}, .flags = {"enter_travel_c"},
    .after =
        "createFeatureLauncher=twins_original twins_original=nil\n"
        "new_ent('Controller',{name='twins_down'})\n"
        "new_ent('RangeSwitch',{name='twins_exit',tag_name='exit_pad',model_name='a_eff_wa',anim_name='a_eff_wa_anim'})\n"
        VIEWS
};

/* Fixed eyes below the ceiling. Pan towards the hero, keeping some space
 * in front of each pile. Blend between mounts near the two boundaries. */
static f32 blend(f32 a, f32 b, f32 t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    return a+(b-a)*t*t*(3-2*t);
}
AE3_WRAP(void, func_005F9D6C, (u8 *self, f32 *eye, f32 *aim)) /* RangeCameraEntity_computeView */
{
    AE3_NEXT(func_005F9D6C)(self,eye,aim);
    if (!enabled(&twins) || !same((const char *)self+0x10,"twins_cam")) return;
    u8 *hero = func_00221644();
    if (!hero) return;
    const f32 *pos = (const f32 *)(hero+0x30);
    /* Keep the eye east of the target while crossing the door seam.
     * Passing directly overhead at x 5.5, z 14.8 reversed stick direction.
     * Stay in front of the TV (x 27) and skirt the plant by the monitors. */
    f32 door=(pos[2]+7)/44, tv=(-pos[2]-30)/26;
    f32 east=(pos[0]+18)/35;
    f32 wall=blend(26,-23,-pos[2]/27);
    eye[0]=blend(blend(blend(18,10,door),4,tv),wall,east);
    eye[2]=blend(blend(38,-12,door),-14,tv);
    aim[0]=pos[0]*(pos[0]>0 ? 0.74f : 0.88f)-2.4f;
    aim[1]=pos[1]+11;
    aim[2]=pos[2]*0.92f;
}
