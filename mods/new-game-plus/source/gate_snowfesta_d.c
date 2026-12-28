#include "tank.h"

const char tank_lines[] =
    "new_ent('VehicleTank',{name='tank',tag_name='tag_tank_d0'}) "
    "new_ent('ChangeArea',{name='ngp_back',box_name='ngp_tank_back',box_name_preload='seek_DtoC',"
         "next_area_name='snowfesta_c',next_spawn_name='player_c2'}) "
    "new_ent('ChangeArea',{name='ngp_on',box_name='load_DtoF',box_name_preload='seek_DtoF',"
         "next_area_name='snowfesta_f',next_spawn_name='player_f'}) "
    "new_ent('SceneParticle',{name='ngp_storm',name_scene_particle='snow',box_name='fubuki_range',"
        "particle_num=5500,particle_speed_x=0.05,particle_speed_y=-0.1,particle_speed_z=0}) "
    "local boxes={1,4,5,6,7,8,10,12,13,14} for i=1,10 do local id=boxes[i] local n='box'..id "
        "lua_param({namespace=n}) lua_param({len_add_sensor=10000,len_add_col=10000}) "
        "new_ent('Breakable',{name=n,model_name='a_snw_d_box',tag_name=n,"
            "effect_after_broken='fx_stg_com_smoke_box',flg_save=false}) "
        "new_ent('Controller',{name='ngp_crate'..id},c_order(1,c_ctrl('trig_wait',{name=n,flag=true}),"
            "c_ctrl('se',{name='st_brk_woodbox',target_name=n}))) "
    "end "
    "lua_param({namespace='ngp_pieces'}) "
    "lua_param({piece_type='SPHERICAL',piece_num=9,piece_model_0='twall_p0',piece_model_1='twall_p1',"
        "piece_model_2='twall_p2',center_altitude=78,piece_size=52,piece_scale=0.7}) "
    "local posts={7,8,17,18} for i=1,4 do local id=posts[i] local n='snw_tank_kabe'..id "
        "lua_param({namespace=n}) lua_param({len_add_sensor=10000,len_add_col=10000}) "
        "new_ent('Breakable',{name=n,model_name='twall1',tag_name='ngp_post'..id,"
            "effect_after_broken='fx_stg_com_smoke_tank',model_name_particle_0='twall_p0',"
            "model_name_particle_1='twall_p1',model_name_particle_2='twall_p2',particle_num=4,"
            "shake_force=0.2,piece_desc_namespace='ngp_pieces',flg_tank=true}) "
        /* In F the striped panel and the animated frame use coincident
         * tags. Only the panel has collision. Pair them at every post. */
        "new_ent('Breakable',{name='ngp_rim'..id,model_name='twall2',tag_name='ngp_post'..id,"
            "anim_after_broken='twall2',sec_deactive=1,flg_disappear=true,flg_tank=true}) "
    "end "
    "new_ent('Controller',{name='ngp_iron'},c_order(1,c_ctrl('trig_wait',{name='snw_tank_kabe7',flag=true}),"
        "c_ctrl('se',{name='st_dor_heavy_iron_break',target_name='snw_tank_kabe7'})))";

int tank_told;
static int arriving, deaths, armed, seen_tank, failed, fired, opened;
static const _Alignas(16) char back[32]="ngp_back", player[32]="player", vehicle[32]="vehicle";

void tank_begin(void)
{
    tank_trail(0);
    tank_told = arriving = deaths = armed = seen_tank = failed = fired = opened = 0;
}

static int driving(void)
{
    return enabled(&tank) && same(func_00207F78(),"snowfesta_d") && tank_story() && func_0020B150(back);
}

const struct OldDoor tank_door = {
    "snowfesta_c", "player_c2", {322,15,-404}, {387,6,-470}, .inside = driving, .hold = 1
};

/* The way back opens only when the hero has been away from it once. The village's way back has the same name. See hooks.c. */
int tank_exit_waits(const u8 *door, s32 shape)
{
    return !armed && shape == 1 && same((const char *)door+0x10,back) && driving();
}

/* One controller for the four waits. Test the same Trigger.on as trig_wait.
 * Send a single kick per intact section, including when the vehicle is lost. */
static const _Alignas(16) char wall[4][32] = {
    "snw_tank_kabe7","snw_tank_kabe8","snw_tank_kabe17","snw_tank_kabe18"
};
static const _Alignas(16) char rim[4][32] = {
    "ngp_rim7","ngp_rim8","ngp_rim17","ngp_rim18"
};
static const _Alignas(16) char kick[32]="kick", blank[32]="";

static void gate(void)
{
    if (opened) return;
    int broken = 0;
    for (int i=0;i<4;++i) {
        u8 *b = func_0020B150(wall[i]);
        /* Trigger.on does not stay high off camera. life reaches zero on
         * a destructive hit or kick, including a distant rescue. */
        if (!b || b[0x88] || *(s32 *)(b+0x68c)<=0) broken |= 1 << i;
    }
    if (!fired && (broken || failed)) {
        fired = 1;
        ae3_log("Tank: release, hits %d, rescue %d",broken,failed);
        for (int i=0;i<4;++i) {
            if (!(broken & (1<<i))) func_0037AC30(wall[i],kick,blank);
            if (func_0020B150(rim[i])) func_0037AC30(rim[i],kick,blank);
        }
    }
    if (broken == 15) {
        opened = 1;
        ae3_log("Tank: all four open");
    }
}

void tank_leaves(const char *area, const char *spawn) /* before stageCommand_changeArea, see hooks.c */
{
    if (opened && !solved(&tank,0) && same(area,"snowfesta_f") && same(spawn,"player_f") && driving()) {
        solve(&tank,0);
        arriving = 1; /* look-read: the next room builds its own counter */
    }
}

void tank_step(void) /* before StagePlaying_update, see hooks.c */
{
    if (arriving && same(func_00207F78(),"snowfesta_f")) {
        arriving = 0;
#ifdef NGP_TEST_BUILD
        s32 old, now;
        copy_bytes(&old, D_00649910 + 0xc4, 4);
#endif
        int paid=grant_mark(REWARD_TANK,20); /* and ten on the way: see tank_trail() */
#ifdef NGP_TEST_BUILD
        copy_bytes(&now, D_00649910 + 0xc4, 4);
        ae3_log("Gate reward %d, delta %d, balance %d to %d.", paid, now-old, old, now);
#endif
        ae3_log("Tank: through gate, paid %d",paid);
    }
    if (driving()) {
        u8 *hero = func_0020B150(player);
        if (hero && !armed) {
            f32 x = *(f32 *)(hero+0x30)-200, z = *(f32 *)(hero+0x38)-272;
            if (x*x+z*z >= 1600) {
                armed = 1;
                ae3_log("Tank: return armed");
            }
        }
        u8 *v = func_0020B150(vehicle);
        /* VehicleEntity_tank_onHit drains +0x60. The wreck can keep the
         * entity's name and active state until the game restores the tank. */
        if (v && *(u32 *)(v+0x4c)<2 && *(f32 *)(v+0x60)>0) seen_tank=1;
        else if (seen_tank && !failed) {
            failed = 1;
            ae3_log("Tank: vehicle lost");
        }
        gate();
    }
}

void tank_death(int last, const void *death)
{
    (void)death;
    if (driving()) {
        if (last) refuse(&tank);
        if (++deaths >= 3) failed = 1;
        armed = seen_tank = fired = opened = 0;
        ae3_log("Tank: death %d, refused %d, open %d",deaths,refused(&tank),failed);
    }
}
