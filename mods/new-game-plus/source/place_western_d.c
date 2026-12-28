#include "guests_west.h"

static const struct Guest rider[] = {
    {"ape_wes_22", NULL, 364, 69, 69, "水", "ape_nrm_safe_b", "ape_nrm_anza2_b", "9/8", .copy = "ape_wes_08"},
    {0}
};

enum Act { SITTING, WATCHING, FOLLOWING, FLEEING };
static enum Act act;
static int passed;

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
    if (dx > 12) passed = 1;
    int seen = dx*hero->dir.x + dz*hero->dir.z < -8;
    enum Act want = SITTING;
    if (passed) {
        want = WATCHING;
        if (seen && d2 < 135*135) want = FLEEING;
        else if (!seen && far) want = FOLLOWING;
    }
    if (want != act && !ended(p)) return;
    act = want;
    if (!p->task) {
        func_003103A8(b, act == FLEEING ? 2 : 0);
        (*b->senses)->target = act == FOLLOWING ? goal : hero->pos;
        if (act == FLEEING && b->triangle) p->task = func_003162E4(b);
        else if (act == FOLLOWING && b->triangle) p->task = func_00316328(b);
        else motion(p, act == SITTING ? "ape_nrm_sit2_b" : "ape_nrm_lookf_b");
    }
}

static const struct Role role = {.guest=rider, .idle=follow};
static int ready(void)
{
    passed = 0;
    act = SITTING;
    if (!motion_exists("ape_nrm_sit2_b") || !motion_exists("ape_nrm_lookf_b")) return 0;
    struct Costume *s = cast(&role);
    if (!s) return 0;
    s->run = 70;
    s->accel = 2;
    return 1;
}

const struct Place carriage = {
    .id = carriage_id, .tick = "faces", .stage = "western", .area = "western_d",
    .guests = rider, .prepare = ready,
    .after = "new_ent('Monkey',{name='ape_wes_22',tag_name='ape_wes_22'})"
};
