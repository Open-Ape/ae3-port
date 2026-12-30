#include "village.h"

/* A solved hut restores the game's own fallen pose, including the roof.
 * Read the wall's trigger after its state machine, even on a lethal hit. */
void hut_step(u8 *wall) /* after BreakableEntity_update, see hooks.c */
{
    if (wall[0x88] && enabled(&palace) && same((char *)wall+0x10, "toire_kabe4_asi_c") &&
        !solved(&palace,1) && same(func_00207F78(),palace.area))
        solve(&palace,1);
}

/* The handhold motion puts the hands at the action's origin. Start at
 * the original floor tag and take hold by the seaward beam. Use an init
 * route because a regular idle can be interrupted when !wait_trigger ends. */
void hut_actions(struct VillageActions *scene)
{
    struct Action *hang=&scene->row[2], *fall=&scene->row[1];
    name32(hang->name,"ngp_hut_hang");
    if (solved(&palace,1)) return;

    scene->count=11;
    scene->offsets[10]=sizeof *scene - sizeof scene->lift;
    scene->edges=7;
    scene->next[6]=2;
    name32(scene->words[2],"!force_move");
    name32(scene->words[3],"ape_nrm_diving_b");
    name32(scene->words[4],"ngp_drop");
    name32(scene->words[6],"ape_nrm_untei_wat1_b");
    /* The alert and tuck lift the head above the grip. Keep both under
     * the eaves. The deck extends 45 units from the hut. Aim between
     * the posts so the diver clears the lip before reaching y=58. */
    hang->from[0]=766; hang->from[1]=74; hang->from[2]=-126;
    hang->flags=2; /* no walk to the point before turning */
    hang->to[0]=-.537f; hang->to[1]=0; hang->to[2]=-.844f;

    /* A player beside the wall can interrupt the route at release.
     * Give flight the same destination as a quiet release. */
    name32(fall->name,"ape_asi_14_esc");
    fall->from[0]=714; fall->from[1]=-21.5f; fall->from[2]=-208;
    fall->flags=2|8; /* neither walk nor turn */
    scene->lift=*fall;
    name32(scene->lift.name,"ape_asi_14_init");
    copy_bytes(scene->lift.from, hang->from, sizeof hang->from);
    scene->lift.from[0]+=hang->to[0];
    scene->lift.from[2]+=hang->to[2];
    scene->lift.verbs=1;
    scene->lift.links=1;
    scene->lift.link=6;

    /* Reuse the beach diver's !jump. A forced move ends under the pier
     * with the land chase still running instead of entering the water. */
    fall->verb=scene->dive.verb;
    fall->verbs=1;
    fall->args=0;
}

int hut_ready(void)
{
    if (!(placed("ngp_hut_box") && placed("ngp_hut_eye") && placed("ngp_hut_at") &&
          placed("ngp_swim_hut") && placed("toire_kabe4") &&
          placed("ball_l") && placed("ball_m") && placed("ball_s") && placed("ball_fall") &&
          model_exists("ape_nop_body_b"))) return 0;
    char m[]="a_asi_c_toire_otimono1";
    for (int i=0;i<3;++i) {
        m[sizeof m-2]='1'+i;
        if (!model_exists(m)) return 0;
    }
    return 1;
}

/* This Lua state lives only during setup. Redirect the one question about 203
 * without changing its byte or interfering with the original island hut. */
const char village_filter[] =
    "function ngp_hut()\n"
    "if not get_capture_flag(551) then\n"
    " if area_get_flag('ball_fall_point') then\n"
    "  new_ent('Monkey',{name='ape_asi_14',tag_name='ngp_swim_hut'})\n"
    " else\n"
    "  local function broken()\n"
    "   return c_ctrl('trig_wait',{name='toire_kabe4_asi_c',flag=true})\n"
    "  end\n"
    "  local function later(name,seconds)\n"
    "   new_ent('Controller',{name=name},c_order(1,broken(),\n"
    "    c_ctrl('wait',{time=seconds}),c_ctrl('trig_access',{name=name,set_flag=true})))\n"
    "  end\n"
    "  for i=1,3 do later('ngp_tip'..i,i*0.5) end\n"
    "  later('ngp_floor',2)\n"
    /* The dive begins with a glance, a turn and a crouch. Start those
     * while the walls tip so the splash fits the original camera shot. */
    "  later('ngp_drop',0.85)\n"
    "  local marks={'ball_l','ball_m','ball_s'}\n"
    "  for i=1,3 do\n"
    "   local m='a_asi_c_toire_otimono'..i\n"
    "   new_ent('RangeSwitch',{name='ngp_splash'..i,tag_name=marks[i],model_name=m,\n"
    "    anim_name=m..'_fall',class_name='dependdoor',trigger_name='ngp_floor'})\n"
    "  end\n"
    "  new_ent('RangeCamera',{name='ngp_hut_cam',class_name='class_default',box_name='ngp_hut_box',\n"
    "   flg_drag_by_player=false,tag_eye='ngp_hut_eye',tag_target='ngp_hut_at',time_enabled=0,time_disabled=0})\n"
    "  new_ent('Controller',{name='ngp_peek'},c_order(1,broken(),c_ctrl('wait',{time=0.4}),\n"
    "    c_ctrl('message',{target_name='ngp_hut_cam',message='touchin'}),\n"
    "    c_ctrl('wait',{time=3}),c_ctrl('message',{target_name='ngp_hut_cam',message='touchout'})))\n"
    "  new_ent('Monkey',{name='ape_asi_14',tag_name='ape_asi_14'})\n"
    " end\n"
    "end\n"
    "end\n"
    "local caught=get_capture_flag\n"
    "get_capture_flag=function(n)\n"
    " if n==203 then return caught(551) end\n"
    " return caught(n)\n"
    "end\n"
    "local gates={toire_kabe1_asi_c='ngp_tip1',toire_kabe2_asi_c='ngp_tip2',\n"
    " toire_kabe3_asi_c='ngp_tip3',toire_yuka1_asi_c='ngp_floor',toire_yuka2_asi_c='ngp_floor'}\n"
    "return function(k,t)\n"
    " if k=='ChangeArea' and t.box_name=='load_CtoA' then t.next_spawn_name='player_from_c' end\n"
    " if k=='Button' and t.name=='sw_toguru_asi_c' then\n"
    "  t.flg_save=true t.flg_once_change=true\n"
    "  if area_get_flag('sw_toguru_asi_c') then t.init_flg=true end\n"
    " end\n"
    /* The makers' sound for it is on none of the discs. */
    " if k=='RangeSwitch' and t.name=='parasol_asi_c' then t.se_name_open='COM3_Glide_Cloth_Open' end\n"
    " if k=='DemoLauncher' and t.name=='democam_pal_asi_c' then return false end\n"
    " if k=='Controller' and t.name=='toire_saru_helper' then return false end\n"
    " if k=='RangeSwitch' and gates[t.name] and t.trigger_name=='toire_kabe4_asi_c' then\n"
    "  t.trigger_name=gates[t.name]\n"
    " end\n"
    " if k=='Breakable' and t.name=='toire_kabe4_asi_c' then t.se_name='st_brk_woodbox' end\n"
    " return true\n"
    "end\n";
