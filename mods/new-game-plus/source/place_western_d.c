#include "guests_west.h"

static const struct Guest rider[] = {
    {"ape_wes_22", NULL, 364, 69, 69, "水", "ape_nrm_safe_b", "ape_nrm_anza2_b", "9/8", .copy = "ape_wes_08"},
    {0}
};

/* Four units toward the aisle from the unused window mark. Keep the
 * seat height and turn a little toward the incoming end of the carriage. */
static const struct Point window[] = {
    {.name="ngp_window", .x=-992.05f, .y=68.25f, .z=25.2f, .rotation={0,-.173648f,0,.984808f}},
    {0}
};
static const _Alignas(16) char seated[][32] = {
    "ape_nrm_sit2_b", "ape_nrm_sit3_b", "ape_nrm_sit1_b"
};
static const struct Cue ride = {
    .name="ngp_window_ride", .verbs=seated, .count=COUNT(seated), .flags=IN_PLACE
};
static const struct Cue *seat;
enum Act { SITTING, LISTENING, NOTICING, WATCHING, FOLLOWING, FLEEING, RESTING };
static enum Act act;
static int passed;
static f32 out_of_sight;

/* The place in the aisle that is nearest to the hero. The makers' floor for monkeys has this carriage alone, from the
 * first to the last seats, so he never comes along to the other cars or on the roof. There he would hop to and fro. */
static struct Vec beside(const struct Hero *hero)
{
    struct Vec v = hero->pos;
    v.x = v.x < -985 ? -985 : v.x > -835 ? -835 : v.x;
    v.z = -61 - 0.127f*v.x;
    return v;
}

static void follow(struct Normal *p, const struct Hero *hero)
{
    struct Ape *b = p->body;
    const struct Vec *pos = &b->model->pos;
    f32 dx = hero->pos.x - pos->x, dz = hero->pos.z - pos->z;
    f32 d2 = dx*dx + dz*dz;
    struct Vec goal = beside(hero);
    f32 gx = goal.x - pos->x, gz = goal.z - pos->z;
    f32 g2 = gx*gx + gz*gz;
    int far = act == FOLLOWING ? d2 > 52*52 && g2 > 22*22 : d2 > 65*65 && g2 > 30*30;
    struct Memory *eyes = *b->senses;
    /* Let the carriage's sight and noise tests wake him before the
     * passenger passes the seat. He tails them only once they go by. */
    if ((act <= LISTENING || act == RESTING) && eyes->alarm) {
        if (!ended(p)) return;
        if (act == RESTING) passed = 1; /* already off the window seat */
        act = NOTICING;
        p->task = func_0030D0DC(b);
        return;
    }
    if (act == NOTICING && p->task) return;
    /* Once exposed he can lose the hero and settle at another seat.
     * Let AlarmedProcess finish its searches and calm-down first. */
    if (act == FLEEING) {
        if (p->task) return;
        act = RESTING;
        passed = 0;
    }
    /* A hero looking back can stop the pursuit before the end of the
     * aisle. After two seconds out of sight, settle by the nearest seat. */
    int lost = passed && (act == WATCHING || act == FOLLOWING) && !eyes->sees && d2 > 135*135;
    out_of_sight = lost ? out_of_sight + D_00635488 : 0;
    if (lost && (g2 <= 30*30 || out_of_sight >= 2)) {
        if (!ended(p)) return;
        func_003167E0(b->senses, 0);
        func_003103A8(b, 0);
        act = RESTING;
        passed = 0;
    }
    if (act == RESTING) {
        if (!p->task) {
            seat = NULL; /* ordinary walking idle, wherever he lost the hero */
            p->task = func_0030D1FC(b, &seat);
        }
        return;
    }
    if (dx > 12 && act >= NOTICING) passed = 1;
    f32 facing = dx*hero->dir.x + dz*hero->dir.z;
    int seen = facing < -8;
    /* Walking past the window isn't looking straight at him. */
    int exposed = passed ? d2 < 135*135 : d2 < 58*58 && facing*facing > .46f*d2;
    enum Act want = eyes->suspicious ? LISTENING : SITTING;
    if (act >= NOTICING) {
        want = WATCHING;
        if (!eyes->friend && eyes->friendly <= 0) {
            if (seen && exposed) want = FLEEING;
            else if (passed && !seen && far) want = FOLLOWING;
        }
    }
    if (act == WATCHING && !passed && eyes->suspicious && d2 > b->row->alert_dist*b->row->alert_dist) {
        if (!ended(p)) return;
        func_003167E0(b->senses, 0);
        want = SITTING;
    }
    if (want != act && !ended(p)) return;
    act = want;
    if (!p->task) {
        func_003103A8(b, act == FLEEING ? 2 : act == WATCHING ? 1 : 0);
        if (act == SITTING) {
            seat = &ride;
            p->task = func_00316C64(b, &seat, 0);
        } else if (act == LISTENING) {
            p->task = func_0030D124(b, 0);
        } else {
            (*b->senses)->target = act == FOLLOWING ? goal : hero->pos;
            if (act == FLEEING && b->triangle) {
                seat = NULL;
                p->task = func_0030D250(b, &seat, 1);
            } else if (act == FOLLOWING && b->triangle) p->task = func_00316328(b);
            else {
                /* LookAround can leave the startled leap looping while he
                 * watches from his seat. Let him sit back down instead. */
                if (!passed) {
                    seat = &ride;
                    p->task = func_00316C64(b, &seat, 0);
                } else motion(p, "ape_nrm_lookr_b");
            }
        }
    }
}

static const struct Role role = {.guest=rider, .idle=follow};
static int ready(void)
{
    passed = 0;
    out_of_sight = 0;
    act = SITTING;
    if (!placed("ngp_window")) return 0;
    for (unsigned i = 0; i < COUNT(seated); ++i)
        if (!motion_exists(seated[i])) return 0;
    struct Profile *s = cast(&role);
    if (!s) return 0;
    waiting_motions("ape_wes_22", 364, "ape_nrm_lookl_b", "ape_nrm_lookr_b");
    s->run = 70;
    s->accel = 2;
    return 1;
}

const struct Place carriage = {
    .id = carriage_id, .tick = "faces", .stage = "western", .area = "western_d",
    .guests = rider, .prepare = ready, .points = window,
    .after = "new_ent('Monkey',{name='ape_wes_22',tag_name='ngp_window'})"
};
