#include "village.h"
#include "borrow.h"
#include "scene.h"

extern f32 func_00331860(f32);                      /* easeInOut */
extern f32 func_0036DA14(f32);                      /* fastSin */
extern void func_0033F7FC(void *, u8, const void *); /* PlayerInterface_setControlled */
extern void func_003503A0(void *, const void *, s32); /* PlayerBody_carry */
extern void *func_0016563C(void *, const char *, const void *); /* effects_playWithMatrix */
extern void func_005CE520(u8 *, void *, s32, s32);   /* ChangeAreaEntity_onTouch */
int call_is_on(void);
void refresh_free_play_count(void);                /* hooks.c */

/* The village has two wooden floor halves, but the raft with the flag
 * belongs to the main island. Keep its files in memory only. If the
 * loan fails the village can still use its own floor and both exits. */
static int at_village(const char *area) { return is_here(&palace,area); }
const struct Source fishing_raft = {
    at_village, NULL, NULL, "/stage/asia_a/bg.pck.sz", "/stage/asia_a/bg.pck",
    "/stage/asia_a", "bg", 5, 6100000, {
        {"f_asi_maruta01","tm2",44128}, {"f_asi_ita04","tm2",22624}, {"f_asi_rope02","tm2",6240},
        {"asi_a_ikada01","i3r static *",125024}, {"asi_a_ikada01","i3m",1572}
    }, .keep=1
};

/* Our two courses. The rock east of the hut precludes sailing straight
 * out. Line up the near logs with the clear strip past the hut posts
 * at Z 1122. Keep the mast off that line. In the village the
 * old swim exit is well beyond the seaward end. */
struct Berth { f32 x, sea, z, dx, dz; };
static const struct Berth island={-110,0,1135,8,72}, village={238,-6.5f,591,-24,121};
static const _Alignas(16) char raft[32]="ngp_float", floor1[32]="ngp_float1", mast[32]="ngp_mast";
static const _Alignas(16) char left[32]="ngp_plank1", right[32]="ngp_plank2";
static const _Alignas(16) char sail_a[32]="ngp_sail", sail_c[32]="ngp_ferry";
static const _Alignas(16) char hide[32]="disp_off", show[32]="disp_on", soft[32]="col_off", solid[32]="col_on", none[32]="";
static const _Alignas(16) char splash[32]="COM2_Water_Surface";
enum Phase { INIT, APPROACH, BELOW, RISING, MOORED, OUT, CHANGING, IN, SETTLING };
struct Trip {
    const struct Berth *port;
    enum Phase phase;
    int armed, touch, skip, owns_controls, passing, filming, carried, checked;
    f32 time, wave, clip, water, x, z, previous, dx, dz;
};
static struct Trip trip;
static const struct Berth *expected;
static int skip_entry;

static void stop_camera(void)
{
    static const f32 still[3]={0};
    if (trip.filming && func_00207F78()) look(still,still,0);
    trip.filming=0;
}

static void clear_passage(void)
{
    expected=NULL;
    skip_entry=0;
}

/* A stage retry, a new slot or a death must never start another crossing.
 * The only thing passed between rooms is which port to approach and
 * whether Start has already been pressed. No saved state is added. */
void raft_begin(void)
{
    stop_camera();
    clear_passage();
    trip = (struct Trip){0};
}

void raft_death(int last, const void *death)
{
    (void)last;
    (void)death;
    raft_begin();
}

static int destination(const char *area, const char *start)
{
    return trip.port==&island ? same(area,"asia_c") && same(start,"player_raft")
                              : same(area,"asia_a") && same(start,"player_from_c");
}

void raft_leaves(const char *area, const char *start)
{
    if (expected && !destination(area,start)) clear_passage();
}

static int submitted(void)
{
    const char *cmd=func_004D60D0();
    return same(cmd,"changeArea") && destination(cmd+0x20,cmd+0x40);
}

static void prepare_port(const struct Berth *port)
{
    int arriving = expected == port && same(area_before(), port == &island ? "asia_c" : "asia_a");
    stop_camera();
    trip = (struct Trip){.port=port, .phase=INIT, .armed=!arriving, .skip=arriving && skip_entry};
    clear_passage();
}

void raft_village(void) { prepare_port(&village); }

/* Keep the hut's existing story unlock. Free Play and Time Attack get
 * their normal temporary set of catches and puzzle flags. */
static int unlocked(void)
{
    return trip.port == &village || D_00649910[0xcc+203] || solved(&palace,2) || discovered(&palace);
}

/* Rotation -40 degrees aligns the logs with the deck. The original
 * collision centre (201.026,0,929.104) rotates to (-443.222,0,840.952).
 * Its 52 by 48.75 footprint is part of the bay's static wall mesh. Give
 * the copy its own moving floor, with the top at sea + 2.275. */
static void position(u8 *entity, f32 x, f32 y, f32 z)
{
    f32 *p=(f32 *)(entity+0x660); /* RangeSwitchEntity.transform.position */
    p[0]=x; p[1]=y; p[2]=z;
}

/* The local switch base is a rectangular box centred on X and Z.
 * Its Y range is -1.720047 to +.860024. The mast is 1.3 by 1.3 by
 * 26 on both sides. In the village another box carries the passenger
 * on a level surface, even when only the old floor halves are visible. */
struct Parts { u8 *model, *deck, *pole, *a, *b; };

static int find_parts(struct Parts *p)
{
    p->model=func_0020B150(raft);
    p->deck=func_0020B150(floor1);
    p->pole=func_0020B150(mast);
    if (!p->deck) return 0;
    if (p->model) return p->pole!=NULL;
    if (trip.port!=&village) return 0;
    p->a=func_0020B150(left);
    p->b=func_0020B150(right);
    return p->a && p->b;
}

static void move(const struct Parts *p, f32 along, f32 lift)
{
    const struct Berth *b=trip.port;
    trip.x=b->x+along*b->dx;
    trip.z=b->z+along*b->dz;
    trip.water=b->sea+lift;
    position(p->deck,trip.x,trip.water+(b==&island ? -2.275f : .758333f),trip.z);
    if (p->model) {
        position(p->model,trip.x+443.2217f,trip.water,trip.z-840.9523f);
        position(p->pole,trip.x,trip.water+17.333333f,trip.z);
    } else {
        position(p->a,trip.x,trip.water+2.20f,trip.z);
        position(p->b,trip.x,trip.water+2.20f,trip.z);
    }
}

static int aboard(const u8 *player)
{
    if (!hero_walks(player)) return 0;
    const u8 *body=hero_body(player);
    if (body[0x851] || *(const s32 *)(body+0x84c) || *(const s32 *)(body+0x7d0)) return 0;
    const f32 *pos=(const f32 *)(player+0x30), *ground=(const f32 *)(body+0x300);
    f32 x=pos[0]-trip.x, z=pos[2]-trip.z, y=pos[1]-trip.water;
    return x>=-24 && x<=24 && z>=-22 && z<=22 && y>=1.55f && y<=3.35f &&
           ground[1]>=trip.water+1.55f && ground[1]<=trip.water+3.35f &&
           *(const f32 *)(body+0x324) > .9f;
}

static int our_door(const u8 *door)
{
    const char *name=(const char *)door+0x10;
    return same(name,sail_a) || same(name,sail_c);
}

/* hooks.c calls this for touches of both the chest and feet. Resolve
 * them together, once, after the collision pass, on a real landing. */
int raft_waits(const u8 *door)
{
    if (!our_door(door) || trip.passing) return 0;
    if (trip.phase==MOORED && trip.armed) trip.touch=1;
    return 1;
}

static int at_port(void)
{
    return trip.port && enabled(&palace) && same(func_00207F78(),trip.port==&island ? "asia_a" : "asia_c");
}

/* The follow camera still aims above the high pier when the feet reach
 * the lower logs. The same lag occurs jumping from the village ramp.
 * A door look would take the stick away during the jump. */
f32 raft_dip(const f32 *aim)
{
    if (!trip.port || trip.filming ||
        (trip.phase!=MOORED && trip.phase!=OUT) || !at_port()) return 0;
    /* A low view already sees the logs. Keep the ordinary follow camera
     * when returning from sea level or aiming with a gadget. */
    f32 dip=aim[1]-trip.port->sea-(trip.port==&island ? 23 : 21);
    if (dip<=0) return 0;
    if (dip>7) dip=7;
    const u8 *player=func_00221644();
    const u8 *body=hero_body(player);
    if (!body || (trip.phase==MOORED && !hero_walks(player) &&
        !(hero_free(body) && hero_action(body)==34))) return 0;
    const f32 *p=(const f32 *)(player+0x30);
    f32 dx=p[0]-trip.x, dz=p[2]-trip.z;
    f32 distance2=dx*dx+dz*dz, height=p[1]-trip.port->sea;
    const f32 inner=28, outer=50;
    if (distance2>=outer*outer || height<=-6 || height>=32 ||
        !playable() || (u8)func_0037D360() || (u8)func_0026CC60()) return 0;
    /* Ease back out on a double jump or a fall into the water. */
    if (height>16) dip*=func_00331860((32-height)/16);
    if (height<2) dip*=func_00331860((height+6)/8);
    if (distance2>inner*inner)
        dip*=func_00331860((outer*outer-distance2)/(outer*outer-inner*inner));
    return dip;
}

static int travelling(void)
{
    return (trip.phase==OUT || trip.phase==IN || trip.phase==SETTLING) && at_port();
}

/* Hold only the timer for an active Time Attack passenger. Includes
 * the final ground carry and the wait for changeArea to be dispatched. */
int raft_holds_time(void)
{
    return trip.owns_controls && at_port() && func_00236634()==3 && guest_run();
}

/* PlayerInterface_setControlled stows gadgets, returns the player to
 * rest, blocks damage and stops the morph gauge. No health or save writes. */
static void board(u8 *player, int arriving)
{
    const f32 *p=(const f32 *)(player+0x30);
    /* Arrive opposite the low end of the ramp, within one jump from rest. */
    trip.dx=arriving ? (trip.port==&island ? -11 : 3) : p[0]-trip.x;
    trip.dz=arriving ? (trip.port==&island ? -13 : -19) : p[2]-trip.z;
    /* The pole is fixed at the centre of the logs. */
    if (trip.dx*trip.dx+trip.dz*trip.dz<36) trip.dx=trip.dx<0 ? -6 : 6;
    _Alignas(16) f32 place[4][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0},{trip.x+trip.dx,trip.water+2.275f,trip.z+trip.dz,1}};
    if (arriving) place[0][0]=place[2][2]=-1;
    func_0033F7FC(*(void **)(player+0x5c),1,place);
    trip.owns_controls=1;
    trip.time=0;
    trip.previous=arriving ? 1 : 0;
    trip.phase=arriving ? IN : OUT;
    if (!trip.skip) func_00362178(splash);
#ifdef NGP_TEST_BUILD
    ae3_log("Raft %s in %s. Skip %d, mode %d.",arriving ? "in" : "out",func_00207F78(),trip.skip,func_00236634());
#endif
}

static void release(u8 *player)
{
    stop_camera();
    clear_passage();
    if (trip.owns_controls && hero_body(player))
        func_0033F7FC(*(void **)(player+0x5c),0,NULL);
    trip.owns_controls=0;
    trip.phase=MOORED;
    trip.skip=trip.armed=trip.touch=0;
    trip.time=0;
}

/* Permanent setup failure follows the same door and guest-count policy
 * as a failed script. Move a stranded island passenger onto the pier.
 * Leave any surviving support still so it cannot carry the hero twice. */
static void failed(u8 *player)
{
    if (trip.owns_controls && hero_body(player)) {
        _Alignas(16) f32 shore[4][4]={{-1,0,0,0},{0,1,0,0},{0,0,-1,0},{-220,14,1090,1}};
        if (trip.port==&village) {
            shore[3][0]=250;
            shore[3][1]=0;
            shore[3][2]=520;
        }
        func_0033F7FC(*(void **)(player+0x5c),0,shore);
    }
    int island_side=trip.port==&island;
    raft_begin();
    area_part_failed(&palace);
    /* A missing actor can be discovered after stageText_load has
     * already included the guests behind this entrance. */
    if (island_side && playable()) refresh_free_play_count();
}

static void settle(void)
{
    trip.phase=SETTLING;
    trip.time=0;
    trip.carried=0;
}

static void return_home(const struct Parts *parts)
{
    stop_camera();
    clear_passage();
    trip.skip=0;
    trip.dx=-10;
    trip.dz=trip.port==&island ? -13 : -7;
    move(parts,0,0);
    /* Stay controlled through the native ground carry on return. */
    settle();
}

/* This callback runs before StagePlaying dispatches a command, never
 * in the area fade. A vanished or replaced request means the passenger
 * is still here. Do not cancel or replace another system's command. */
void raft_step(void)
{
    telescope_step();
    if (!trip.port) return;
    if (!at_port()) {
        raft_begin();
        return;
    }
    if (trip.phase!=INIT && trip.phase!=CHANGING) return;
    struct Parts parts;
    if (!func_0020B150(trip.port==&island ? sail_a : sail_c) || !find_parts(&parts)) {
        failed(func_00221644());
        return;
    }
    if (trip.phase==CHANGING && (!expected || !submitted() || trip.checked++))
        return_home(&parts);
}

/* The normal drag matrix already carries a passenger. Correct the
 * remaining displacement only, including a skip over several frames. */
AE3_WRAP(void, func_0035043C, (u8 *body)) /* PlayerBody_followGround */
{
    AE3_NEXT(func_0035043C)(body);
    if (!trip.owns_controls || !at_port() || !body[0x47d] || body!=hero_body(func_00221644())) return;
    const f32 *at=(const f32 *)(body+0x20);
    _Alignas(16) f32 delta[4][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0},
        {trip.x+trip.dx-at[0],trip.water+2.275f-*(f32 *)(body+0x5c),trip.z+trip.dz-at[2],1}};
    func_003503A0(body,delta,-1);
    trip.carried=1;
}

/* START is bit 1 in the game's processed pad. While we have control
 * use it to finish the crossing, leaving normal pause input alone. */
AE3_WRAP(s32, func_004D9048, (void))
{
    if (trip.owns_controls && travelling() && (D_006496F8.pressed & 2)) {
        trip.skip=1;
        return 0;
    }
    return AE3_NEXT(func_004D9048)();
}

/* Our tracking shot follows the course, without the raft's bob.
 * Spawn short-lived splashes by distance travelled, never per draw. */
static void film(f32 along)
{
    const struct Berth *b=trip.port;
    int returning=trip.phase==IN;
    f32 back=returning ? 1 : -1;
    /* On the way out from the ramp, shoot from the rider's side of the
     * pole so the flag doesn't cover their face. The island has a cliff. */
    f32 side=b==&island ? -50 : (!returning && trip.dx>0 ? 68 : -68);
    f32 eye[]={trip.x+side, b->sea+43, trip.z+back*65};
    f32 at[]={trip.x+trip.dx*.35f, b->sea+10, trip.z-back*7};
    /* A skip gets one view of the true endpoint before the fade. */
    look(eye,at,trip.skip ? D_00635488 : .06f);
    trip.filming=1;
    if (trip.skip || (along-trip.previous)*-back<.105f) return;
    trip.previous=along;
    static const _Alignas(16) char cue[32]="fx_com_splash_s";
    _Alignas(16) s32 effect[4];
    _Alignas(16) f32 rim[4][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0},{trip.x,b->sea,trip.z+back*24,1}};
    func_0016563C(effect,cue,rim);
}

/* Keep StagePlaying and the ordinary fade and change-area command. */
static void sail(u8 *door, u8 *player, const struct Parts *parts, f32 bob)
{
    if (!hero_body(player)) {
        move(parts,0,0);
        release(player);
        return;
    }
    if (trip.phase==SETTLING) {
        if (trip.skip) stop_camera();
        trip.time+=D_00635488;
        if ((trip.carried && trip.time>=.07f) || trip.time>=.30f) release(player);
        return;
    }
    if (*func_004D60D0() || (u8)func_0037D360() || trip.time>3) {
        return_home(parts);
        return;
    }
    if (D_006496F8.pressed&2) trip.skip=1;
    trip.time+=D_00635488;
    f32 t=trip.skip ? 1 : trip.time/1.65f;
    if (t>1) t=1;
    f32 along=func_00331860(t);
    if (trip.phase==IN) along=1-along;
    move(parts,along,bob);
    if (!trip.skip || trip.filming || trip.phase==OUT) film(along);
    if (t<1) return;
    if (trip.phase==IN) {
        settle();
    } else if (!call_is_on()) {
        trip.passing=1;
        func_005CE520(door,player,0,1);
        trip.passing=0;
        if (!door[0xa4] || !submitted()) {
            return_home(parts);
            return;
        }
        expected=trip.port==&island ? &village : &island;
        skip_entry=trip.skip;
        trip.checked=0;
        trip.phase=CHANGING;
    }
}

AE3_WRAP(void, func_005CEAF0, (u8 *door)) /* ChangeAreaEntity_update */
{
    AE3_NEXT(func_005CEAF0)(door);
    if (!trip.port || trip.phase==CHANGING || !our_door(door) || !at_port()) return;
    u8 *player=func_00221644();
    struct Parts parts;
    if (!find_parts(&parts)) {
        failed(player);
        return;
    }
    u8 *model=parts.model;
    if (trip.phase==INIT) {
        func_0037AC30(floor1,hide,none);
        if (parts.pole) func_0037AC30(mast,hide,none);
        if (trip.port==&village) {
            func_0037AC30(left,soft,none);
            func_0037AC30(right,soft,none);
            if (model) {
                func_0037AC30(left,hide,none);
                func_0037AC30(right,hide,none);
            } else if (parts.pole) func_0037AC30(mast,soft,none);
        }
        if (!unlocked()) {
            func_0037AC30(raft,hide,none);
            func_0037AC30(floor1,soft,none);
            func_0037AC30(mast,soft,none);
            move(&parts,0,-16);
            trip.phase=BELOW;
        } else trip.phase=trip.armed ? MOORED : APPROACH;
    }
    if (trip.phase==APPROACH) {
        if (!hero_free(hero_body(player)) || (u8)func_0037D360() || *func_004D60D0()) return;
        move(&parts,trip.skip ? 0 : 1,0);
        board(player,1);
    }
    if (trip.phase==BELOW) {
        static const _Alignas(16) char wall[32]="toire2_asi_a", rise[32]="COM2_Water_JumpOut";
        const u8 *b=func_0020B150(wall);
        if (b && b[0x88] && !unlocked()) solve(&palace,2);
        if (!unlocked()) return;
        trip.phase=RISING;
        func_0037AC30(raft,show,none);
        func_00362178(rise);
        ae3_log("The raft comes up.");
    }
    if (trip.phase==RISING) {
        trip.time+=D_00635488;
        if (trip.time<.85f) {
            move(&parts,0,16*(func_00331860(trip.time/.85f)-1));
            return;
        }
        func_0037AC30(floor1,solid,none);
        func_0037AC30(mast,solid,none);
        trip.phase=MOORED;
        trip.time=0;
    }
    /* LoopTrip samples the switch's timer. Our free-standing copy has no
     * trigger to wind that timer, so advance it by a game step ourselves. */
    if (model) {
        f32 length=*(const f32 *)(model+0x710);
        if (length>0) {
            trip.clip+=D_00635488;
            if (trip.clip>=length) trip.clip-=length;
            *(f32 *)(model+0x650)=trip.clip;
        }
    }
    trip.wave+=D_00635488;
    if (trip.wave>=2.4f) trip.wave-=2.4f;
    f32 bob=.23f*func_0036DA14(trip.wave*2.61799388f);
    if (travelling()) {
        sail(door,player,&parts,bob);
        return;
    }
    move(&parts,0,bob);
    int touch=trip.touch;
    trip.touch=0;
    if (!player) return;
    const f32 *p=(const f32 *)(player+0x30);
    if (!trip.armed) {
        f32 x=p[0]-trip.x, z=p[2]-trip.z;
        if (x < -29 || x > 29 || z < -27 || z > 27) trip.armed=1;
        return;
    }
    if (touch && aboard(player) && playable() && all_running(func_0020B288()) &&
        !*func_004D60D0() && !call_is_on() && !(u8)func_0037D360() && !(u8)func_0026CC60()) {
        /* Allow another jump from the logs before the boat sets off. */
        trip.time+=D_00635488;
        if (trip.time>=.12f) board(player,0);
    } else trip.time=0;
}

static const struct Point landing[] = {
    {.name="player_from_c", .x=-220, .y=14, .z=1090, .rotation={0,.707107f,0,.707107f}},
    {.name="ngp_raft_a", .x=333.2217f, .y=0, .z=294.0477f, .width=1,.height=1,.depth=1,
     .rotation={0,-.34202014f,0,.93969262f}},
    {.name="ngp_float1", .x=-110, .y=-2.275f, .z=1135, .width=4, .height=.35f, .depth=3.75f},
    {.name="ngp_mast", .x=-110, .y=-60, .z=1135, .width=.111843f,.height=10.077243f,.depth=.094474f},
    {.name="ngp_AtoC", .x=-110, .y=3, .z=1135, .shape=1, .width=48, .height=12, .depth=44},
    {0}
};

static int landing_ready(void)
{
    prepare_port(&island);
    return placed("ngp_AtoC") && placed("player_from_c") && placed("ngp_raft_a") &&
           placed("ngp_mast") && model_exists("sw_toguru2_base") &&
           placed("ngp_float1") && model_exists("wbox_s") && model_exists("asi_a_ikada01") &&
           motion_exists("asi_a_ikada01") && func_0036EEBC() >= 512000;
}

const struct Door asia_raft = {
    .place=&palace, .area="asia_a",
    .points=landing, .prepare=landing_ready,
    .after="new_ent('ChangeArea',{name='ngp_sail',box_name='ngp_AtoC',next_area_name='asia_c',next_spawn_name='player_raft'})\n"
           "new_ent('RangeSwitch',{name='ngp_float1',tag_name='ngp_float1',model_name='wbox_s',flg_scale_normalize=false})\n"
           "new_ent('RangeSwitch',{name='ngp_mast',tag_name='ngp_mast',model_name='sw_toguru2_base',flg_scale_normalize=false})\n"
           "new_ent('RangeSwitch',{name='ngp_float',tag_name='ngp_raft_a',model_name='asi_a_ikada01',"
           "anim_name='asi_a_ikada01',anim_behavior='LoopTrip'})"
};
