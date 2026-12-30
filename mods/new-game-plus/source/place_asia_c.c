#include "village.h"
#include "borrow.h"


static int on_beach(const char *area) { return is_here(&palace, area); }

/* Borrow the packing and shoveling motions and the tool only. The Snow Festival task
 * itself launches snowballs and keeps looking for a target. */
const struct Source shovel = {
    on_beach, NULL, &palace,
    "/stage/snowfesta_a/character.pck.sz", "/stage/snowfesta_a/character.pck", "/stage/snowfesta_a", "character", 5, 2000000,
    {{"ape_yki_kaki1_b", "i3m", 11884}, {"ape_yki_kaki2_b", "i3m", 12124},
     {"ape_yki_r_scop_b", "i3r", 14998}, {"ape_yki_scop_b", "tm2", 5376},
     {"ape_yki_dan2_b", "i3m", 9308}}
};

static int available(void)
{
    return ae3_has_file("stage/asia_c/area.luc");
}

static const struct Point starts[] = {
    /* The hollow in the sculpture holds Sandy's neck. See sand_asia_c.c. */
    {.name="ape_asi_16", .x=SAND_X, .y=SAND_HEIGHT, .z=SAND_Z, .replace=1},
    {.name="ape_asi_19", .x=-335.6f, .y=.28f, .z=-336, .rotation={0,-.67559f,0,.73728f}},
    /* The shovel mesh is relative to jnt_handR. Keep the grip at the common
     * first and last pose of both swings, tipping the blade down 16 degrees
     * into the sand. The placement includes the inverse bind transform. */
    {.name="ngp_spade", .x=-337.70797f, .y=12.54626f, .z=-334.57887f,
     .width=1, .height=1, .depth=1, .rotation={-.34496016f,-.29417189f,.83139442f,.32132337f}},
    /* Leave the catch targets on the seats. Only the posed models are lifted. */
    {.name="ape_asi_30", .x=243.44462f, .y=8.21f, .z=-561.83109f, .rotation={0,.176645f,0,.984275f}},
    {.name="ape_asi_18", .x=-190.75688f, .y=20.39f, .z=207.40305f, .replace=1},
    /* Face out from the cave mouth. The emblem is at (-495,-471) and
     * the generator keeps its own mark inside the cave. */
    {.name="ngp_cave_watch", .x=-564, .y=106.8f, .z=-445, .rotation={0,.8783f,0,.4781f}},
    {.name="ape_asi_15", .x=-136, .y=-.27f, .z=-417, .replace=1},
    {.name="ngp_hut_eye", .x=545, .y=116, .z=-148},
    {.name="ngp_hut_at", .x=746, .y=64, .z=-154},
    {.name="ngp_hut_box", .shape=1, .width=1, .height=1, .depth=1, .y=-300},
    {.name="ngp_swim_hut", .x=732, .y=-12, .z=-166},
    {.name="player_raft", .x=250, .y=0, .z=520, .rotation={0,1,0,0}},
    {.name="player_default", .x=250, .y=0, .z=520, .replace=1},
    {.name="player_c", .x=250, .y=0, .z=520, .replace=1},
    {.name="player_clear", .x=-280, .y=0, .z=-480},
    {.name="ngp_tel", .x=60, .y=-4.3f, .z=-520}, /* a blue phone: call_sites.c */
    {.name="ngp_CtoA", .x=238, .y=-3.5f, .z=591, .shape=1, .width=48, .height=12, .depth=44},
    {.name="ngp_raft_c", .x=681.2217f, .y=-6.5f, .z=-249.9523f, .width=1,.height=1,.depth=1,
     .rotation={0,-.34202014f,0,.93969262f}},
    /* A single flat collision surface. The two local floor halves have
     * raised edges and serve only as a visual fallback for the flag. */
    {.name="ngp_float1", .x=238, .y=-5.741667f, .z=591, .width=4.473707f,.height=1.763518f,.depth=3.542781f},
    {.name="ngp_mast", .x=238, .y=-60, .z=591, .width=.111843f,.height=10.077243f,.depth=.094474f},
    {.name="ngp_plank1", .x=238, .y=-60, .z=591, .width=2.35f,.height=.35f,.depth=2.18f},
    {.name="ngp_plank2", .x=238, .y=-60, .z=591, .width=2.35f,.height=.35f,.depth=2.18f},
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
    {"ape_asi_16", NULL, 0, 0, 192, "黄", "ape_nrm_safe_b", "ape_nrm_anza1_b", "7/18", "ape_asi_14", "default", "ape_nrm_body_b"},
    {"ape_asi_17", "ape_asi_17_a", 554, 206, 206, "黄", "ape_nrm_kayui_b", "ape_nrm_lookl_b", "8/22", .alert_look=.5f},
    {"ape_asi_19", NULL, 563, 563, 193, "黄", "ape_nrm_kayui_b", "ape_nrm_lookf_b", "7/19", "ape_asi_14", "default", "ape_nrm_body_b"},
    {"ape_asi_30", NULL, 564, 564, 343, "黄", "ape_nrm_lookl_b", "ape_nrm_safe_b", "7/20", "ape_asi_14", "default", "ape_nrm_body_b"},
    {"ape_asi_18", NULL, 565, 565, 280, "黄", "ape_nrm_safe_b", "ape_nrm_lookr_b", "7/21", "ape_asi_14", "default", "ape_nrm_body_b"},
    {0}
};

static int actions_ready;
static int ready(void)
{
    raft_village();
    if (!actions_ready) return 0;
    actions_ready = 0;
    struct Profile *swimmer = profile_of("ape_asi_15");
    struct Profile *sand = profile_of("ape_asi_16");
    struct Profile *hut = profile_of("ape_asi_14");
    if (!sand || sand->number != 0 || !swimmer || swimmer->number != 365 || !hut || hut->number != 551) return 0;
    struct Profile *dig = profile_of("ape_asi_19");
    if (!dig || dig->number != 563 || !is_borrowed(&shovel) || !placed("ngp_spade")) return 0;
    /* Only the nearest level of a monkey model draws its attachments. */
    name32(dig->far,"");
    name32(dig->parts[3],"ape_nrmy_pants_b");
    name32(dig->parts[8],"ape_yki_r_scop_b");
    beach_sight(dig,74);
    dig->angle = 110;
    dig->walk = 32;
    dig->near = 14;
    if (!chairs_ready()) return 0;
    sand_ready(sand);
    /* The swimmer must not start his escape while the player is at the sand sculpture. */
    beach_sight(swimmer, 160);
    swimmer->angle = 165;
    struct Profile *crab = profile_of("ape_asi_17");
    if (!crab || crab->number != 554) return 0;
    /* The cliff is a hundred units above the beach. Watch the high path
     * without hearing players below. Give a landing behind him less room. */
    crab->alert_delay = .1f;
    crab->alert_dist = 88;
    crab->near = 96;
    crab->angle = 160;
    crab->height = 90;
    crab->interval = .5f;
    struct Profile *called = profile_of("ape_asi_17_a");
    if (called && called->number == 554) called->walk = 34;
    for (unsigned i = 0; i < COUNT(crab->sight); ++i)
        crab->sight[i] = i < 3 ? 110 : 270;
    /* The hut costume has no separate shorts. Dress the two ordinary bodies like ape_asi_03. */
    name32(swimmer->parts[0], "ape_nrm_body_b");
    name32(swimmer->parts[3], "ape_nrmy_pants_b");
    name32(sand->parts[3], "ape_nrmy_pants_b");
    if (!solved(&palace,1)) hut->walk = 108;
    return hut_ready() && placed("toguru") && placed("parasoru") && placed("ape_asi_17_a") &&
           placed("ngp_cave_watch") && model_exists("ape_kan_body_b") &&
           placed("player_raft") && placed("player_default") && placed("player_c") &&
           placed("player_clear") && placed("ngp_CtoA") && placed("ngp_raft_c") && placed("load_CtoA") &&
           placed("ngp_float1") && placed("ngp_mast") && model_exists("sw_toguru2_base") &&
           placed("ngp_plank1") && placed("ngp_plank2") && placed("vol_must_die") &&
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
    .guests=villagers, .available=available, .prepare=ready, .back = &(const struct Back){"asia_a", "player_default"},
    .begin=raft_begin, .step=raft_step, .death=raft_death, .leaves=raft_leaves, .points=starts,
    .flags={"enter_asia_c"}, .filter=village_filter, .open_riddle=unfinished,
    .riddles={"sw_toguru_asi_c","ball_fall_point"},
    .world="<area bgm=\"s_25\" se=\"none\" frameskip=\"false\" note=\"\" name=\"asia_c\"/>",
    .after="ngp_hut()\n"
           "new_ent('ChangeArea',{name='ngp_ferry',box_name='ngp_CtoA',next_area_name='asia_a',next_spawn_name='player_from_c'})\n"
           "new_ent('RangeSwitch',{name='ngp_float',tag_name='ngp_raft_c',model_name='asi_a_ikada01',"
           "anim_name='asi_a_ikada01',anim_behavior='LoopTrip'})\n"
           "new_ent('RangeSwitch',{name='ngp_float1',tag_name='ngp_float1',model_name='sw_toguru2_base',flg_scale_normalize=false})\n"
           "new_ent('RangeSwitch',{name='ngp_mast',tag_name='ngp_mast',model_name='sw_toguru2_base',flg_scale_normalize=false})\n"
           "for i=1,2 do local p='ngp_plank'..i\n"
           " new_ent('RangeSwitch',{name=p,tag_name=p,flg_scale_normalize=false,model_name='a_asi_c_toire_yuka'..i}) end\n"
           "if not area_get_flag('sw_toguru_asi_c') then\n"
           " new_ent('DemoLauncher',{name='democam_pal_asi_c',watch_trigger_name='sw_toguru_asi_c',"
           " flg_save=true,path_name='democam_pal_asi_c_path',time_enabled=0,time_disabled=0},{'ape_asi_17'}) end\n"
           "new_ent('Monkey',{name='ape_asi_17',tag_name='ngp_cave_watch'})\n"
           "new_ent('Monkey',{name='ape_asi_16',tag_name='ape_asi_16'})\n"
           "new_ent('RangeSwitch',{name='ngp_spade',tag_name='ngp_spade',model_name='ape_yki_r_scop_b'})\n"
           "new_ent('Monkey',{name='ape_asi_19',tag_name='ape_asi_19'})\n"
           "new_ent('Monkey' ,{name='ape_asi_15',tag_name='ape_asi_15'})\n"
           "new_ent('Monkey',{name='ape_asi_30',tag_name='ape_asi_30'})\n"
           "new_ent('Monkey',{name='ape_asi_18',tag_name='ape_asi_18'})\n"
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
    static const char *const rows[] = {
        "ape_asi_15_init","as_ape_14_1","ape_asi_14_idle","ape_asi_17_idle",
        "ape_asi_17_esc","as_ape_17_03","ape_asi_17_a_init","as_ape_17_02_2","ape_asi_15_esc"
    };
    static const u16 edges[] = {0,1,3,7,5};
    static const u8 links[] = {1,0,1,1,1,0,0,1,0};
    unsigned edge=0;
    for (unsigned i=0;i<COUNT(rows);++i) {
        const struct Action *row=&file->row[i];
        if (file->offsets[i]!=64+80*i || row->name[31] || !same(row->name,rows[i]) ||
            row->links!=links[i] || row->arg+row->args>20 || row->verb+row->verbs>20) return 0;
        if (row->links) {
            if (row->link!=edge || file->next[edge]!=edges[edge]) return 0;
            ++edge;
        }
    }
    return file->row[5].verb==12 && file->row[5].arg==9 && file->row[5].args==3 &&
           file->row[6].verb==13 && file->row[6].verbs==2 &&
           same(file->words[12],"!hide") && same(file->words[13],"!force_move");
}

const void *village_actions(const void *raw)
{
    const struct VillageActions *file = raw;
    static _Alignas(16) struct VillageActions scene;
    actions_ready=0;
    if (enabled(&palace) && playable() && same(func_00207F78(),"asia_c") && local_actions(file)) {
        copy_bytes(&scene,file,1440);
        struct Action *idle=&scene.row[0], *run=&scene.row[8];
        idle->from[0]=-136; idle->from[1]=-.27f; idle->from[2]=-417;
        idle->to[0]=0; idle->to[2]=1;
        name32(scene.words[0],"ape_nrm_lookl_b");
        /* Idle where the escape ended. Walking back to the beach at swimming height puts him under the sand. */
        idle->flags=2;
        idle->verbs=1;
        run->args=0;
        /* Run down the wet sand and dive at the foam. */
        name32(scene.words[16],"!force_move");
        name32(scene.words[17],"ape_nrm_run_b");
        run->verbs=2;
        /* The visible sand and collision separate at the waterline.
         * Use the dry strip where both meet, then jump before the foam. */
        run->from[0]=-136; run->from[1]=-1.1f; run->from[2]=-402;
        run->link=5; run->links=1;
        scene.count=10; scene.edges=6; scene.offsets[9]=1440; scene.next[5]=9;
        scene.dive=*run;
        name32(scene.dive.name,"ngp_swimmer_dive");
        scene.dive.from[0]=-58; scene.dive.from[1]=-21.5f; scene.dive.from[2]=-282;
        name32(scene.words[18],"!jump");
        scene.dive.verb=18; scene.dive.verbs=1; scene.dive.links=0;
        /* The Genie alone calls the dancing double out of the hole.
         * Keep the first crab on watch with a clear path back inside. */
        struct Action *crab = &scene.row[3];
        crab->from[0]=-564; crab->from[1]=106.8f; crab->from[2]=-445;
        crab->to[0]=.84f; crab->to[2]=-.543f;
        crab->flags=2;
        name32(scene.words[7],"ape_nrm_lookf_b");
        /* Walk diagonally to the left of the hero rather than towards
         * the player camera. The lip outside the cave is at y=106.7. */
        scene.row[6].from[0]=-546; scene.row[6].from[1]=106.8f; scene.row[6].from[2]=-481;
        scene.row[4].flags=2|8;
        scene.row[7].flags=8;
        scene.row[7].from[0]=-579; scene.row[7].from[1]=106.7f; scene.row[7].from[2]=-437;
        /* Keep the original !hide and let the Genie stage call 554 back.
         * If the form is locked, finish the escape one point earlier so
         * the monkey remains catchable on this visit. */
        if (*(s32 *)(D_00649910 + 0x1c + 4*4) != 2)
            scene.row[7].links=0;
        hut_actions(&scene);
        actions_ready=1;
        return sand_actions(&scene);
    }
    return file;
}
/* The original catch writes its byte before endGetyou. Mark completion here, while
 * the player is still in the field, even on the very last catch. */
AE3_WRAP(void, func_002081F4, (s32 result))
{
    if (enabled(&palace) && playable() && same(func_00207F78(),palace.area)) {
        const u8 *caught=D_00649910+0xcc;
        if (caught[0] && caught[365] && caught[551] && caught[554] && caught[563] && caught[564] && caught[565])
            grant_mark(REWARD_VILLAGE);
    }
    AE3_NEXT(func_002081F4)(result);
}
