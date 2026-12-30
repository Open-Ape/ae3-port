#include "harbor.h"
#include "borrow.h"
#include "guests_west.h"

extern s32 func_0037AB94(const char *); /* isTriggerOn */
static const _Alignas(16) char button[32]="sw_kabe_ara_d";
static const _Alignas(16) char dock[32]="arabian_d", quay[32]="ngp_quay";
static f32 aboard;
static int may_leave;
static int present(void) { return ae3_has_file("stage/arabian_d/area.luc"); }

static const struct Guest pirates[]={
    {"ape_ara_13",NULL,102,183,175,"黄","ape_nrm_wlk_b","ape_nrm_jmp_b","5/6", .alert_look=.5f},
    {"ape_ara_14",NULL,509,184,178,"赤","ape_nrm_std_b","ape_nrm_lookf_b","9/19", .alert_look=.5f},
    {0}
};

/* The harbour supplies both swords but no motions. The captain points
 * like a director, and the swordsman next door uses this same blade. */
static int signal_here(const char *area) { return is_here(&harbour,area) && (!CAUGHT(CAPTAIN) || !CAUGHT(GUNNER)); }
static int blade_here(const char *area) { return is_here(&harbour,area) && (!CAUGHT(CAPTAIN) || !CAUGHT(GUNNER)); }
const struct Source captain_signal = {
    signal_here, NULL, NULL,
    "/stage/space_d/character.pck.sz", "/stage/space_d/character.pck", "/stage/space_d", "character", 1, 1500000,
    {{"ape_dir_atk_b", "i3m", 21748}}
};
const struct Source pirate_blade = {
    blade_here, NULL, NULL,
    "/stage/arabian_c/character.pck.sz", "/stage/arabian_c/character.pck", "/stage/arabian_c", "character", 1, 1500000,
    {{"ape_arb_attacka_c", "i3m", 16728}}
};

static char filter[1024], after[16000];
static int append(char *buffer, unsigned capacity, const char *text)
{
    unsigned i=0;
    while (i<capacity && buffer[i]) ++i;
    while (*text && i+1<capacity) buffer[i++]=*text++;
    if (i>=capacity || *text) return 0;
    buffer[i]=0;
    return 1;
}

static void reset_orders(void);
static int ready(void)
{
    reset_orders();
    harbor_reset();
    may_leave=!CAUGHT(GUNNER) || !CAUGHT(CAPTAIN);
    aboard=0;
    if (!placed("player_d1") || !placed("player_clear") || !placed("ngp_quay") ||
        !placed("hug1_ara_d") || !placed("load_DtoB") || !placed(button) ||
        !model_exists("a_ara_d_kobune") || !model_exists("a_ara_d_kibako") ||
        !model_exists("a_ara_d_fukuro")) return 0;
    int blade=motion_exists("ape_arb_attacka_c");
    EACH_APE(m, &harbour) {
        struct Profile *row=profile_of(m->name);
        if (!row || row->number!=m->number) continue;
        row->alert_delay=.5f; /* ape_ara_08 */
        if (m->number == GUNNER) {
            /* Watch the ladder across the deck, even on the leg back
             * to the rail. The mast can still hide the approaching hero. */
            row->near = 55;
            row->angle = 165;
            row->alert_delay = row->alert_look = .25f;
            row->alert_dist = 140;
            for (unsigned i=0; i<COUNT(row->sight); ++i) row->sight[i] = 155;
        }
        if (blade && same(row->escape[0],"melee_slow"))
            name32(row->escape[0],"blow_arabian_fast");
    }
    filter[0]=after[0]=0;
    if (!append(filter,sizeof filter,
        /* Three of the six crates still carry a test: a hundred points of
         * strength, and a loop that sends a column of water up from each. */
        "local still={ef_drop1_hev_b=1}\n"
        "for i=1,5 do still['kobune'..i..'_ara_d']=1 still['box'..i..'_ara_d']=1 end\n"
        "for i=1,3 do still['fukuro'..i..'_ara_d']=1 end\n"
        "return function(k,t)\n"
        " if t.name=='warp_DtoB' then t.next_spawn_name='player_from_d' end\n"
        " if k=='Breakable' and t.hp==100 then t.hp=nil t.effect_after_broken='fx_test_box2' end\n"
        " return not still[t.name] or k=='Platform' end")) return 0;
    return append(after,sizeof after,
        "new_ent('Revive',{name='ngp_landings'},{'revive_a00','ngp_quay_checkpoint'},"
        "{'ngp_revive_deck','ngp_rail_checkpoint','ngp_deck_checkpoint'})\n") &&
        append(after,sizeof after,moving_floors) && append(after,sizeof after,dry_route) &&
        append(after,sizeof after,cannon_lines) &&
        (CAUGHT(GUNNER) || append(after,sizeof after,
         "new_ent('Monkey',{name='ape_ara_13',tag_name='ape_ara_13'})\n")) &&
        (CAUGHT(CAPTAIN) || append(after,sizeof after,
         "new_ent('Monkey',{name='ape_ara_14',tag_name='ape_ara_14'})\n"));
}

static int unfinished(void) { return !solved(&harbour,0); }
const struct Place harbour={
    .id=harbour_id,.tick="lost",.stage="arabian",.area="arabian_d",
    .available=present,.points=harbor_points,.guests=pirates,.step=harbor_gate_step,
    .filter=filter,.riddles={"sw_kabe_ara_d"},.open_riddle=unfinished,.after=after,.prepare=ready,.back = &(const struct Back){"arabian_b", "player_b1"},
    .flags={"enter_arabian_d","democam00_ara_d"},
    .world="<area bgm=\"s_23\" se=\"none\" frameskip=\"false\" note=\"\" name=\"arabian_d\"/>"
};

/* PlayerBody continues to update at the far end of the ship even when
 * the pole is out of range. A jump past the boat does not take the ferry,
 * and on a later visit it leaves only with somebody who was on the ship:
 * on his way there the boat is the step below the pole. */
AE3_WRAP(void,func_003432A8,(u8 *body))
{
    AE3_NEXT(func_003432A8)(body);
    if (!enabled(&harbour) || !playable() || !same(func_00207F78(),dock)) return;
    if (!solved(&harbour,1) && !body[0x47d]) {
        static const f32 road[3]={295,48,-74}, street[3]={611,59,-116};
        look(road,street,1.15f);
        solve(&harbour,1);
    }
    harbor_clock(body);
    if (!solved(&harbour,0) && (u8)func_0037AB94(button)) solve(&harbour,0);
    if (!CAUGHT(GUNNER) || !CAUGHT(CAPTAIN)) return;
    grant_mark(REWARD_HARBOUR);
    const u8 *player=func_00221644();
    if (!player) return;
    const f32 *pos=(const f32 *)(player+0x30);
    f32 x=pos[0]+430,z=pos[2]-100;
    if (pos[1]>50 && (pos[0]<-475 || (pos[0]<-455 && pos[1]>80))) may_leave=1; /* the deck, or the strip beside the rail */
    if (may_leave && x*x<14*14 && z*z<33*33 && pos[1]>-13 && pos[1]<3) {
        aboard+=D_00635488;
        /* In every step, as a door does: a menu that is open drops the order.
         * But never in place of another one. The end of a catch is ordered
         * once, and the game would wait for it for ever. */
        if (aboard>.4f && !*func_004D60D0()) func_002082CC(dock,quay);
    } else aboard=0;
}

/* The gunner walks the strip between the ladder and the mast. The
 * original idle walk could take him up to the stern before the crossing.
 * On alarm, leave him his sword events and the whole ship's escape mesh. */
/* Point out the ladder to the captain before checking the rail. */
static const _Alignas(16) char ladder[][32] = {"ape_nrm_lookf_b", "ape_dir_atk_b", "ape_nrm_lookr_b"};
static const _Alignas(16) char rail[][32] = {"ape_nrm_lookl_b", "ape_nrm_std_b"};
static struct Cue deck[2] = {
    {.name="ape_ara_13_idle", .place={-546,57,-81}, .direction={.35f,0,.937f},
     .verbs=ladder, .count=COUNT(ladder), .next=(const struct Cue *const[]){deck+1}, .links=1},
    {.name="ngp_deck_rail", .place={-582,57,-81}, .direction={.91f,0,.414f},
     .verbs=rail, .count=COUNT(rail), .next=(const struct Cue *const[]){deck}, .links=1}
};
const struct Cue *deck_action(void)
{
    if (!in_play(&harbour)) return NULL;
    deck[0].count = is_borrowed(&captain_signal) ? COUNT(ladder) : 1;
    deck[0].flags = IN_ORDER;
    return deck;
}

/* The captain keeps his station. Borrow only his calm task. The gunner,
 * capture, the blow of all monkeys, the dance and all that follows his leap
 * remain native. */
struct DeckModel { u8 pad[0x40]; struct Vec pos; };
struct DeckEvents { void *first; s32 count; };
struct DeckBody {
    void *parts,*entity;
    struct Profile *profile;
    int options;
    void *motions;
    struct DeckModel *model;
    void *turn,*feet;
    struct Memory **eyes;
    struct DeckEvents *events;
    void *mesh,*range,*triangle;
};
struct DeckNormal {
    void *table;
    struct DeckBody *body;
    u8 pad[0x20];
    void *task;
    int result;
    u8 flags[2],hit;
};
extern void *func_0030E188(void *,void *); /* createEvent */
extern s32 func_00316448(void); /* the hero wears the monkey costume */
extern s32 func_0031765C(void); /* player_isAlive */

/* The lip is outside the main deck mesh. Watch from it without walking
 * to the player or tracking him through the hull below. */
static const _Alignas(16) char lookout[][32] = {"ape_nrm_lookf_b", "ape_nrm_lookr_b", "ape_nrm_lookl_b"};
static const struct Cue stairs = {
    .name="ngp_watch_stairs", .verbs=lookout, .count=COUNT(lookout), .flags=IN_PLACE
};
static const struct Cue *post;
enum Orders { WATCH, NOTICE, POINT, GUARD, STUN, HOP, FREE };
static enum Orders order;
static f32 rest;
static struct Vec launch;
static void reset_orders(void) { order=WATCH; rest=0; post=NULL; }

int captain_calm(struct DeckNormal *p,s32 stop) /* see hooks.c. Zero: not the captain */
{
    struct DeckBody *b=p->body;
    if (stop || !enabled(&harbour) || !b || !b->profile ||
        b->profile->number!=CAPTAIN || !same(func_00207F78(),dock) ||
        !playable() || order==FREE)
        return 0;
    const u8 *player=func_00221644();
    if (!player) return 1;
    if (order<STUN && !p->hit && func_00317714(b)) return 0;
    const int friend_of_his=(u8)func_00316448();
    const struct Vec *target=(const struct Vec *)(player+0x30);
    struct Vec pos=b->model->pos;
    f32 dx=target->x-pos.x,dz=target->z-pos.z, dist=dx*dx+dz*dz;
    static const _Alignas(16) char watch[32]="ape_nrm_lookf_b", point[32]="ape_dir_atk_b";
    if (rest>0) rest-=D_00635488;
    if (p->hit && order<STUN) {
        if (p->task && !func_003161B8(&p->task,0,0,1)) return 1;
        p->hit=0;
        void *hit=(u8 *)p+0x40;
        func_00317DFC(b,hit);
        p->task=func_00310F34(b,hit);
        order=STUN;
    }
    struct Memory *eyes=*b->eyes;
    if (order==WATCH && eyes->alarm && !friend_of_his) {
        if (p->task && !func_003161B8(&p->task,0,0,1)) return 1;
        p->task=func_0030D0DC(b);
        order=NOTICE;
    }
    if (order==NOTICE && !p->task) {
        order=POINT;
        p->task=func_0030C15C(b,motion_exists(point) ? point : watch,1,0);
        rest=.73f;
    }
    /* He may defend himself now. Let him finish the signal if nobody
     * comes close enough to interrupt it. */
    if (order==POINT && rest<=0) order=GUARD;
    if (order==WATCH || order==GUARD) {
        /* Keep him at his station even if he must use the old lunge. */
        const f32 sx=target->x+627,sz=target->z+251;
        if (order==GUARD && dist<34*34 && target->y>pos.y-18 && rest<=0 && !friend_of_his &&
            sx*sx+sz*sz<45*45 && (u8)func_0031765C() && b->events && b->events->count) {
            if (p->task && !func_003161B8(&p->task,0,0,1)) return 1;
            func_003103A8(b,2);
            (*b->eyes)->target=*target;
            p->task=func_0030E188(b,b->events->first);
            rest=2;
        } else if (!p->task) {
            if (order==GUARD && (friend_of_his || (dist>147*147 && eyes->suspicious))) {
                func_003167E0(b->eyes,0);
                post=NULL;
                order=WATCH;
            }
            if (order==WATCH) {
                func_003103A8(b,0);
                if (eyes->suspicious && !friend_of_his) {
                    p->task=func_0030D124(b,0);
                } else {
                    if (!post) func_00276598(b->model,func_0041D640(-573-pos.x,-215-pos.z));
                    post=&stairs;
                    p->task=func_00316C64(b,&post,0);
                }
            } else {
                func_003103A8(b,1);
                /* LookAround exits immediately while the alarm is up.
                 * Give the captain a fresh, interruptible look so his
                 * last turn or sword swing cannot loop at the rail. */
                p->task=func_0030C15C(b,watch,1,0);
            }
        }
    } else if (!p->task && order==STUN) {
        /* Clear the raised lip before descending to the main deck. */
        static const _Alignas(16) char jump[32]="ape_nrm_jmp_b";
        launch=pos;
        rest=1;
        func_00276598(b->model,func_0041D640(-610-pos.x,-194-pos.z));
        p->task=func_0030C15C(b,jump,1,0);
        order=HOP;
    } else if (order==HOP) {
        f32 t=rest>0 ? 1-rest : 1;
        b->model->pos=(struct Vec){launch.x+(-610-launch.x)*t,
            launch.y+(56.85f-launch.y)*t+94*t*(1-t),launch.z+(-194-launch.z)*t,1};
        if (rest>0) {
            if (p->task) func_003161B8(&p->task,0,0,0);
            return 1;
        }
        if (p->task && !func_003161B8(&p->task,0,0,1)) return 1;
        /* From here on he is a monkey like all others: startled, he runs,
         * calms down, can be stunned again, loses his patience. */
        func_0030FFD0(b,NULL);
        func_003167E0(b->eyes,1);
        (*b->eyes)->target=*target;
        order=FREE;
        return 0;
    }
    if (p->task) func_003161B8(&p->task,0,0,0);
    return 1;
}

/* The old anchor shot starts at y -11.8 immediately behind the new
 * middle sack. Lift this view, then restore the sampled camera. Its
 * look-at point is 100 units down the lens, short of the actual hull. */
extern f32 D_00647AF0[],D_00647B00[];
AE3_WRAP(void,func_004DDDBC,(void)) /* CameraSceneProcess_update */
{
    f32 *eye=D_00647AF0,*at=D_00647B00;
    if (enabled(&harbour) && same(func_00207F78(),dock) && (u8)func_0037D360() &&
        eye[0]>-250 && eye[0]<-150 && eye[2]>-55 && eye[2]<20 && eye[1]<10) {
        f32 y=eye[1],target=at[1];
        eye[1]=y+27;
        at[1]=target+13;
        AE3_NEXT(func_004DDDBC)();
        eye[1]=y;
        at[1]=target;
    } else AE3_NEXT(func_004DDDBC)();
}
