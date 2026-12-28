#include "guests_west.h"

static const struct Guest bride[] = {
    {"ape_ngp_bride", NULL, 363, 5, 4, "黄", "ape_nrm_wlk_b", "ape_nrm_kayui_b", "6/1", .copy="ape_sea_05"},
    {0}
};
static const struct Point altar[] = {
    {.name="ape_ngp_bride", .x=-8, .y=6.55f, .z=-103, .rotation={0,0.887f,0,0.46175f}},
    {.name="navrange_ngp_chapel", .shape=1, .x=0, .y=18, .z=22, .width=175, .height=80,
     .depth=320, .lines={"ape_ngp_bride"}},
    {0}
};
static const _Alignas(16) char sword[32] = "ape_bde_r_nihonto_b";

static const struct Vec home = {-8, 6.55f, -103, 1};
static const f32 half_turned = 2.1818f;

/* She waits. A blow stuns her as any monkey, and then she has eight seconds of anger, which run on while she is
 * stunned again. The first biscuit that the hero loses ends them too. */
enum State { WAIT, STUN, CHASE, HOME, LAST_STEPS, BESIDE };
static enum State state;
static f32 anger, energy, away;      /* seconds left; the most energy the hero had; seconds on the way home */
static int piano, turned;

static f32 health(void)
{
    f32 value;
    copy_bytes(&value, D_00649910+8, sizeof value);
    return value;
}
static int peaceful(void) { return piano && D_00649910[0xcc+5]; } /* the pianist was caught before her eyes */

static void go_home(struct Ape *b)
{
    func_002767B8(b->model,sword,0);
    b->row->near=15;
    b->madness=0;
    b->mentality=b->row->mentality;
    func_003103A8(b,0);
    anger=away=0;
    state=HOME;
}

static void arrive(struct Normal *p, const struct Hero *hero)
{
    if (!ended(p)) return;
    p->body->model->pos=home;
    func_00276598(p->body->model,half_turned);
    func_0030FFD0(p->body,NULL);
    (*p->body->senses)->target=hero->pos;
    state=WAIT;
}

/* The game's own way over steps and leaps brings her near her place. It knows no exact goal, so she
 * walks the last steps over the open floor before the piano by herself. */
static void return_home(struct Normal *p, const struct Hero *hero)
{
    struct Ape *b=p->body;
    struct Vec *pos=&b->model->pos;
    f32 dx=home.x-pos->x, dz=home.z-pos->z;
    f32 far=__builtin_sqrtf(dx*dx+dz*dz);
    away+=D_00635488;
    if (away>14) { arrive(p,hero); return; } /* never lost, whatever has happened to her */
    if (state==HOME) {
        if (far>24 || pos->y<5) {
            (*b->senses)->target=home;
            if (!b->triangle) func_0030FFD0(b,NULL);
            if (!p->task) p->task=func_00316328(b);
            return;
        }
        if (!ended(p)) return;
        state=LAST_STEPS;
    }
    /* Somebody stands on her place: she waits beside it, as ready to be angry as in it. */
    f32 hx=home.x-hero->pos.x, hz=home.z-hero->pos.z;
    if (hx*hx+hz*hz<100 && far>1) {
        state=BESIDE;
        if (away>7) away=7;
        (*b->senses)->target=hero->pos;
        if (!ended(p)) return;
        motion(p,"ape_nrm_std_b");
        return;
    }
    state=LAST_STEPS;
    f32 step=b->row->run*D_00635488;
    if (far<=step) { arrive(p,hero); return; }
    if (!p->task) motion(p,"ape_nrm_run_b");
    func_00276598(b->model,func_0041D640(dx,dz));
    pos->x+=dx*step/far; pos->y+=(home.y-pos->y)*step/far; pos->z+=dz*step/far;
    func_0030FFD0(b,NULL);
}

static void wait_at_altar(struct Normal *p, const struct Hero *hero)
{
    struct Ape *b=p->body;
    if (anger>0) anger-=D_00635488;
    if (p->hit && p->power>0 && ended(p)) {
        if ((state==WAIT || state==BESIDE) && !peaceful()) { anger=7.85f; energy=health(); }
        func_00317DFC(b,p->blow);
        p->task=func_00310F34(b,p->blow);
        state=STUN;
    }
    p->hit=0;
    if (state==STUN) {
        if (p->task) return;
        if (anger<=0) {
            go_home(b);
        } else {
            state=CHASE;
            func_002767B8(b->model,sword,1);
            b->row->near=245;
            b->mentality=0;
            (*b->senses)->target=hero->pos;
            p->task=func_003153A0(b);
        }
    }
    if (state==CHASE) {
        if (health()>energy) energy=health();
        if (p->task && anger>0 && health()>=energy) return;
        if (!ended(p)) return;
        go_home(b);
    }
    if (state>=HOME) { return_home(p,hero); return; }
    if (peaceful() && !turned) {
        if (!ended(p)) return;
        /* No seated dress motion in the chapel. Glance back at the piano. */
        (*b->senses)->target=(struct Vec){0.57f,12.89f,-118.8f,1};
        motion(p,"ape_nrm_lookf_b");
        turned=1;
    }
    if (!p->task) {
        func_002767B8(b->model,sword,0);
        motion(p,"ape_nrm_std_b");
    }
}

static const struct Role role = {.guest=bride, .idle=wait_at_altar, .handles_hit=1};

static int ready(void)
{
    piano = !D_00649910[0xcc + 5];
    turned = 0;
    anger = 0;
    state = WAIT;
    if (!placed("ape_sea_04dummy") || !placed("player_clear") || !placed("navrange_ngp_chapel") ||
        !motion_exists("ape_nrm_std_b") || !motion_exists("ape_nrm_lookf_b") || !motion_exists("ape_nrm_run_b"))
        return 0;
    /* The local pianist supplies the stage-one defaults. The outfit and
     * hand match 04b outside. All three models are in this room's pack. */
    struct Costume *s = cast(&role);
    if (!s) return 0;
    name32(s->part[0], "ape_bde_body_b");
    name32(s->part[1], "ape_bde_h_veil_b");
    name32(s->part[2], "ape_nrm_heru_b");
    name32(s->part[3], "ape_nrm_head_b");
    name32(s->hand, sword);
    name32(s->mad[0], "melee_slow");
    s->run = 56;
    s->accel = 2;
    name32(s->mad[1], "");
    s->madness = 6;
    s->mentality = 1;
    s->recover = 1;
    return 1;
}

const struct Place chapel = {
    .id = chapel_id, .tick = "faces", .stage = "seaside", .area = "seaside_b",
    .guests = bride, .points = altar, .prepare = ready,
    .after = "new_ent('Monkey',{name='ape_ngp_bride',tag_name='ape_ngp_bride'})"
};
