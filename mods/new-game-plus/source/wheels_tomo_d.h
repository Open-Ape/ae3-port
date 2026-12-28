#ifndef NGP_WHEELS_TOMO_D_H
#define NGP_WHEELS_TOMO_D_H
/* The hero's two wheels, with the makers' models and places. A wheel without a LightHandler of
 * its own stops the game. Four blows switch one on for 15 seconds. Both are help and no lock.
 *
 * Wheel 1 brings out seven resting blocks between pier and second room. They stay for the
 * rest of the visit. (Holding the ten moving blocks, as planned, is no help: where they
 * rest there are gaps of 96 between them, and a double jump carries 60.)
 * Wheel 2 lets the two fans hurt nobody while it is on. */
#define WHEEL_LINES \
    "new_ent('LightHandler',{name='ngp_light_2'})\n" \
    "new_ent('HeroSwitch',{name='ngp_tunnel_1',tag_name='sw_hero1',light_handler_name='ngp_light_2'})\n" \
    "new_ent('LightHandler',{name='ngp_light_3'})\n" \
    "new_ent('HeroSwitch',{name='ngp_tunnel_2',tag_name='sw_hero2',light_handler_name='ngp_light_3'})\n" \
    "local function wheel(n,on) return c_ctrl('trig_wait',{name=n,flag=on}) end\n" \
    "local function send(n,m) return c_ctrl('message',{message=m,target_name=n}) end\n" \
    "for i=1,7 do local p='ngp_step'..i\n" \
    " new_ent('Collidable',{name=p,tag_name=p,model_name='a_tomo_d_block'})\n" \
    " if not area_get_flag('ngp_steps_out') then new_ent('Controller',{name='ngp_out'..i},c_order(1,send(p,'disp_off'),send(p,'col_off'),wheel('ngp_tunnel_1',true)," \
    "c_ctrl('wait',{time=0.25*i}),send(p,'disp_on'),send(p,'col_on'),c_ctrl('se',{name='COM2_Block_Move'}))) end\n" \
    "end\n" \
    "new_ent('Controller',{name='ngp_fans'},c_order(-1,wheel('ngp_tunnel_2',true),send('fun_a_tom_d1','sensor_off'),send('fun_a_tom_d2','sensor_off')," \
    "wheel('ngp_tunnel_2',false),send('fun_a_tom_d1','sensor_on'),send('fun_a_tom_d2','sensor_on')))\n"
#endif
