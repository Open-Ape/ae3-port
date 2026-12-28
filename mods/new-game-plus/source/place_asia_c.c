#include "village.h"
#include "borrow.h"


static int available(void)
{
    return ae3_has_file("stage/asia_c/area.luc");
}

static const struct Point starts[] = {
    {.name="ngp_hut_eye", .x=700, .y=75, .z=-60},
    {.name="ngp_hut_at", .x=769, .y=59, .z=-118},
    {.name="ngp_hut_box", .shape=1, .width=1, .height=1, .depth=1, .y=-300},
    {.name="ngp_swim_hut", .x=732, .y=-12, .z=-166},
    {.name="player_raft", .x=250, .y=0, .z=520, .rotation={0,1,0,0}},
    {.name="player_default", .x=250, .y=0, .z=520, .replace=1},
    {.name="player_c", .x=250, .y=0, .z=520, .replace=1},
    {.name="player_clear", .x=-280, .y=0, .z=-480},
    {.name="ngp_tel", .x=60, .y=-4.3f, .z=-520}, /* a blue phone: call_sites.c */
    {.name="ngp_CtoA", .x=215, .y=-5, .z=560, .shape=1, .width=40, .height=30, .depth=40},
    /* Two halves of a local timber floor, meeting on their common hinge. */
    {.name="ngp_float1", .x=215, .y=-4.6f, .z=560, .width=1.6f,.height=1,.depth=1.6f},
    {.name="ngp_float2", .x=215, .y=-4.6f, .z=560, .width=1.6f,.height=1,.depth=1.6f},
    /* A dash of the Cyber Ace can slip through the outer wall on the cliff. The makers' volume for whoever has fallen out of the stage lies
     * below the sea, and the sea catches a hero first, for ever. These lie on the water, outside the wall only. */
#define OUT(N,X0,X1,Z0,Z1) {.name="vol_ngp_out" #N, .x=((X0)+(X1))/2.f, .y=22, .z=((Z0)+(Z1))/2.f, .shape=1, \
                            .width=(X1)-(X0), .height=54, .depth=(Z1)-(Z0), .lines={"fall"}}
    OUT(0, -1148,1150, -965,-812), OUT(1, -1148, -60, -812,-690), OUT(2, -1148,-462, -690,-614), OUT(3, -1148,-556, -614,-486),
    OUT(4, -1148,-716, -486,-200), OUT(5, -1148,-630, -200, 275), OUT(6,   320,1150, -812,-766), OUT(7,   692,1150, -766,-636),
    OUT(8,   792,1150, -636,-514), OUT(9,   858,1150, -514,-402),
#undef OUT
    {0}
};

static const struct Guest villagers[] = {
    {"ape_asi_14", NULL, 551, 203, 203, "黄", "ape_nrm_samui_b", "ape_nop_nobos_m", "4/15"},
    {"ape_asi_15", NULL, 365, 365, 48, "黄", "ape_nrm_safe_b", "ape_nrm_swim_b", "7/17", "ape_asi_14"},
    {"ape_asi_17", "ape_asi_17_a", 554, 206, 206, "黄", "ape_nrm_kayui_b", "ape_nrm_lookl_b", "8/22"},
    {0}
};

static int ready(void)
{
    struct Profile *swimmer = profile_of("ape_asi_15");
    struct Profile *hut = profile_of("ape_asi_14");
    if (!swimmer || swimmer->number != 365 || !hut || hut->number != 551) return 0;
    name32(swimmer->parts[0], "ape_nrm_body_b");
    _Static_assert(__builtin_offsetof(struct Profile, number) == 26*32 + 30*4, "swimmer tuning");
    u8 *tuning = (u8 *)swimmer + 26*32;
    copy_bytes(tuning + 29*4, tuning + 10*4, 4);
    if (!solved(&palace,1)) {
        f32 speed = 108;
        copy_bytes((u8 *)hut + 26*32 + 29*4, &speed, 4);
    }
    return hut_ready() && placed("toguru") && placed("parasoru") && placed("ape_asi_17_a") &&
           placed("ape_asi_17") && model_exists("ape_kan_body_b") &&
           placed("player_raft") && placed("player_default") && placed("player_c") &&
           placed("player_clear") && placed("ngp_CtoA") && placed("load_CtoA") &&
           placed("ngp_float1") && placed("ngp_float2") && placed("vol_must_die") &&
           model_exists("a_asi_c_toire_yuka1") && model_exists("a_asi_c_toire_yuka2") &&
           func_0036EEBC() >= 1048576;
}

/* A card may have travelled without its side file. When 551 has already
 * been caught the script omits the hut, so there is no wall left to hit. */
static int unfinished(void)
{
    return !solved(&palace,0) || (!solved(&palace,1) && !D_00649910[0xcc + 551]);
}
const struct Place palace = {
    .id = palace_id, .tick="lost", .stage="asia", .area="asia_c",
    .guests=villagers, .available=available, .prepare=ready, .back = &(const struct Back){"asia_a", "player_default"}, .step = telescope_step, .points=starts,
    .flags={"enter_asia_c"}, .filter=village_filter, .open_riddle=unfinished,
    .riddles={"sw_toguru_asi_c","ball_fall_point"},
    .world="<area bgm=\"s_25\" se=\"none\" frameskip=\"false\" note=\"\" name=\"asia_c\"/>",
    .after="ngp_hut()\n"
           "new_ent('ChangeArea',{name='ngp_back',box_name='ngp_CtoA',next_area_name='asia_a',next_spawn_name='player_from_c'})\n"
           "for i=1,2 do local p='ngp_float'..i\n"
           " new_ent('RangeSwitch',{name=p,tag_name=p,model_name='a_asi_c_toire_yuka'..i}) end\n"
           "if not area_get_flag('sw_toguru_asi_c') then\n"
           " new_ent('DemoLauncher',{name='democam_pal_asi_c',watch_trigger_name='sw_toguru_asi_c',"
           " flg_save=true,path_name='democam_pal_asi_c_path',time_enabled=0,time_disabled=0},{'ape_asi_17'}) end\n"
           "new_ent('Monkey',{name='ape_asi_17',tag_name='ape_asi_17'})\n"
           "new_ent('Monkey' ,{name='ape_asi_15',tag_name='ape_asi_15'})\n"
};
/* The two "15" actions are an abandoned hanging loop at y=149.
 * Reuse the two names, moving the escape target into open water. Only
 * recognise this exact nine-record layout, never edit the disc buffer. */
static int local_actions(const struct VillageActions *file)
{
    s32 bytes;
    if (!file || file_in("/stage/asia_c", "asq", "actionseq", &bytes)!=file || bytes!=1440 ||
        file->count!=9 || file->names!=20 || file->strings!=784 ||
        file->edges!=5 || file->links!=1424) return 0;
    for (int i=0;i<9;++i)
        if (file->offsets[i] != 64+80*i) return 0;
    return same(file->row[0].name,"ape_asi_15_init") &&
           same(file->row[8].name,"ape_asi_15_esc");
}

const void *village_actions(const void *raw)
{
    const struct VillageActions *file = raw;
    static _Alignas(16) struct VillageActions scene;
    if (enabled(&palace) && playable() && same(func_00207F78(),"asia_c") && local_actions(file)) {
        copy_bytes(&scene,file,1440);
        struct Action *idle=&scene.row[0], *run=&scene.row[8];
        name32(idle->name,"ape_asi_15_idle");
        idle->from[0]=-167; idle->from[1]=-1; idle->from[2]=-435;
        name32(scene.words[0],"ape_nrm_lookl_b");
        idle->verbs=1;
        run->args=0;
        /* Follow the slope before diving. The sand at z=-270 is ankle deep. */
        name32(scene.words[16],"!force_move");
        name32(scene.words[17],"ape_nrm_run_b");
        run->verbs=2;
        run->from[0]=-113; run->from[1]=-9; run->from[2]=-206;
        run->link=5; run->links=1;
        scene.count=10; scene.edges=6; scene.offsets[9]=1440; scene.next[5]=9;
        scene.dive=*run;
        name32(scene.dive.name,"ngp_swimmer_dive");
        scene.dive.from[0]=-81; scene.dive.from[1]=-21.5f; scene.dive.from[2]=-63;
        name32(scene.words[18],"!jump");
        scene.dive.verb=18; scene.dive.verbs=1; scene.dive.links=0;
        /* The dancer keeps the makers' own places on the cliff: from the
         * parasol the hero gets up there with the flyer. */
        name32(scene.words[7],"ape_mgc_dncwlk0_b");
        /* The makers let 554 hide at the last rock until somebody dances on
         * the genie's stage. Without that form nobody would ever get at
         * the guest again, so the show goes on there instead. */
        scene.row[5].args=0;
        scene.row[5].verbs=1;
        name32(scene.words[12],"ape_mgc_dncwlk0_b");
        hut_actions(&scene);
        file=&scene;
    }
    return file;
}
/* The original catch writes its byte before endGetyou. Reward here, while
 * the player is still in the field, even on the very last catch. */
AE3_WRAP(void, func_002081F4, (s32 result))
{
    if (enabled(&palace) && playable() && same(func_00207F78(),palace.area)) {
        const u8 *caught=D_00649910+0xcc;
        if (caught[365] && caught[551] && caught[554])
            grant_mark(REWARD_VILLAGE,50);
    }
    AE3_NEXT(func_002081F4)(result);
}
