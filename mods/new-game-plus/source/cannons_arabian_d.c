#include "harbor.h"
#define GUN(n,a,b,c,d,e) \
    "new_ent('Cannon',{name='cannon_0" #n "',tag_name='cannon" #n "_ara_d'," \
    "r_mad_accuracy=15,r_within_range=0,scale=0.5,elevation=1/4," \
    "box_name_search_0='ngp_range1',box_name_search_1='ngp_range2'," \
    "box_name_search_2='ngp_range3',box_name_search_3='ngp_range4',box_name_search_4='ngp_range5'," \
    "box_name_target_0='aim" #a "_ara_d',box_name_target_1='aim" #b "_ara_d'," \
    "box_name_target_2='aim" #c "_ara_d',box_name_target_3='aim" #d "_ara_d'," \
    "box_name_target_4='aim" #e "_ara_d',eff_name_fired='fx_stg_com_smoke1'," \
    "eff_name_smoke='fx_stg_com_smoke2',eff_name_bomed='fx_stg_com_waterbom1'," \
    "min_altitude=-21.5,fire_at_tag_name=true})\n"
/* The two in the ports aft. Without a search box they never fire. */
#define MUTE(n) \
    "new_ent('Cannon',{name='cannon_0" #n "',tag_name='cannon" #n "_ara_d'," \
    "r_mad_accuracy=35,r_within_range=0,scale=0.5,elevation=1/4,fire_at_tag_name=true})\n"
const char cannon_lines[] =
    GUN(1,1,4,7,10,13) GUN(2,2,5,8,11,14) GUN(3,3,6,9,12,15) MUTE(4) MUTE(5);

extern f32 func_00372254(f32,f32); /* cannon_angleOfXZ */
/* One round in three from number two can range a stone. Latch its centre
 * when loading. The ball never tracks the player during the three seconds
 * before firing or in flight. Keep all fifteen original targets in use. */
static int salvo, ranging;
static void secondary(u8 *gun,u8 *state)
{
    static const f32 stones[][3]={
        {140,-9,-64},{92,-9,-60},{36,-9,-76},{-20,-18,-90},
        {-67,-9,-66},{-114,-8,-43},{-161,-9,-19},{-216,-9,-13},
        {-271,-8,-6},{-327,-9,0},{-382,-18,6},{-403,-9,50}
    };
    f32 *point=(f32 *)(state+0x50);
    if (*(f32 *)(state+0x40)==0) {
        ranging=0;
        const u8 *p=func_00221644();
        if (!p || (++salvo%3)) return;
        const f32 *feet=(const f32 *)(p+0x30);
        for (int i=0;i<(int)COUNT(stones);++i) {
            f32 dx=feet[0]-stones[i][0],dz=feet[2]-stones[i][2];
            if (dx*dx+dz*dz>22*22) continue;
            copy_bytes(point,stones[i],12);
            /* Boat one lies diagonally. An aim at floor level clips the
             * near end about 33 units short. Clear it and splash amidships. */
            if (i==3) { point[1]=-9; point[2]+=12; }
            ranging=1;
            break;
        }
    }
    if (ranging) {
        f32 *base=(f32 *)(gun+0x30),*yaw=(f32 *)(gun+0x464);
        f32 turn=func_00372254(point[0]-base[0],point[2]-base[2])-*yaw;
        if (turn>3.141593f) turn-=6.283186f;
        if (turn< -3.141593f) turn+=6.283186f;
        *yaw+=turn>.015f?.015f:turn<-.015f?-.015f:turn;
    }
}
static f32 clock_time;
static int on_quay, warned, cease;
static int here(void)
{
    return enabled(&harbour) && same(func_00207F78(),"arabian_d");
}
void harbor_reset(void)
{
    salvo=ranging=0;
    clock_time=0;
    on_quay=warned=0;
    cease=1;
}
void harbor_clock(u8 *body)
{
    const u8 *player=func_00221644();
    if (!player) { cease=1; return; }
    const f32 *pos=(const f32 *)(player+0x30);
    f32 x=pos[0]-221,z=pos[2]+69;
    cease=body[0x47d] || CAUGHT(GUNNER) || pos[0]<-412 || pos[0]>394 || pos[1]>50;
    /* or he is past it already: he came back to life on the deck */
    if (!on_quay && (x*x+z*z<=71*71 || pos[0]<148)) on_quay=1;
    if (on_quay && !body[0x47d]) clock_time+=D_00635488;
}

/* A gun that nobody serves keeps still. The game turns all of them after
 * the hero. */
AE3_WRAP(void,func_005C9738,(u8 *state)) /* AimingState_onUpdate */
{
    if (here() && (cease || *(f32 *)(*(u8 **)(state+0x14)+0x30)<-570)) return;
    AE3_NEXT(func_005C9738)(state);
}

/* AimingState has already selected a named target. Keep its three-second
 * timer and ease the first salvo apart. FireingState stores the point
 * after the timer. Cannon one's warning lands about 1.75 s after launch. */
AE3_WRAP(void,func_005CA430,(u8 *state))
{
    if (here()) {
        if (!playable() || (u8)func_0037D360() || cease || !on_quay || CAUGHT(GUNNER)) return;
        u8 *gun=*(u8 **)(state+0x14);
        f32 *pos=(f32 *)(gun+0x30), *timer=(f32 *)(state+0x40);
        if (!warned) {
            if (pos[0]<-468 || clock_time<1.25f) return;
            f32 *point=(f32 *)(state+0x50);
            point[0]=134; point[1]=-15; point[2]=-92;
            *(f32 *)(gun+0x464)=func_00372254(point[0]-pos[0],point[2]-pos[2]);
            *timer=3;
            warned=1;
            ae3_log("Harbour warning.");
        } else if (pos[0]<-500 && clock_time<2.25f) return;
        else if (pos[0]<-468 && pos[0]>-500) secondary(gun,state);
    }
    AE3_NEXT(func_005CA430)(state);
}

AE3_WRAP(void,func_005C64EC,(u8 *ball))
{
    /* No other shot can land inside the warning interval. */
    if (here() && (clock_time<4.5f || (u8)func_0037D360() || !playable() || cease || CAUGHT(GUNNER))) return;
    AE3_NEXT(func_005C64EC)(ball);
}
