#include "guests_west.h"

extern void func_0027651C(struct Puppet *, s32); /* Puppet_show */

/* Toytown. Two campers mind the banana above the climb. Use the outfits
 * of the two local drivers, leaving both cars and the SOS scene alone. */
static const struct Guest campers[] = {
    {"ape_toy_camp1", NULL, 568, 568, 150, "黄", "ape_nrm_buchi1_b", "ape_nrm_bakuchu_b", "8/10", "ape_toy_09"},
    {"ape_toy_camp2", NULL, 569, 569, 151, "青", "ape_nrm_gmfnd_b", "ape_nrm_piyo1_b", "8/11", "ape_toy_10"},
    {0}
};

/* Flank the spit across its short axis. The walkable sides of the
 * fire are faces 269 and 262. Stand clear of the feet of both trestles. */
static const struct Point camp_marks[] = {
    {.name="ape_toy_camp1", .x=-2904.0f, .y=649.5f, .z=-1600.5f, .rotation={0,0.581212f,0,0.813752f}},
    {.name="ape_toy_camp2", .x=-2868.0f, .y=649.5f, .z=-1581.0f, .rotation={0,-0.899240f,0,0.437456f}},
    {0}
};

/* Sizzle sweeps a hand toward the coals, calls and wipes his brow.
 * Peels hops impatiently, watches the banana and answers. The two
 * 340-tick lists start the calls at 120 and 160, before turn time.
 * NormalProcess can interrupt either camper independently. */
static const _Alignas(16) char tend[][32] = {"ape_nrm_gmtry_b"};
static const _Alignas(16) char smoke[][32] = {"ape_ext_sos1_b", "ape_nrm_safe_b"};
static const _Alignas(16) char wait_for_banana[][32] = {"ape_nrm_buchi1_b", "ape_nrm_std_b"};
static _Alignas(16) char fine[2][32];
static const struct Cue *across[2];
static const struct Cue cooking[4] = {
    {.name="ape_toy_camp1_init", .place={-2904.0f,649.5f,-1600.5f,1}, .direction={0.945925f,0,0.324385f,1},
     .verbs=tend, .count=COUNT(tend), .next=&across[0], .links=1, .flags=IN_ORDER},
    {.name="ngp_camp_call", .place={-2904.0f,649.5f,-1600.5f,1}, .direction={0.945925f,0,0.324385f,1},
     .verbs=smoke, .count=COUNT(smoke), .next=(const struct Cue *const[]){cooking}, .links=1, .flags=IN_ORDER},
    {.name="ape_toy_camp2_init", .place={-2868.0f,649.5f,-1581.0f,1}, .direction={-0.786756f,0,-0.617264f,1},
     .verbs=wait_for_banana, .count=COUNT(wait_for_banana), .next=&across[1], .links=1, .flags=IN_ORDER},
    {.name="ngp_camp_reply", .place={-2868.0f,649.5f,-1581.0f,1}, .direction={-0.786756f,0,-0.617264f,1},
     .verbs=fine, .count=COUNT(fine), .next=(const struct Cue *const[]){cooking+2}, .links=1, .flags=IN_ORDER}
};

static int camp_ready(void)
{
    if (func_0036EED0() < 384 * 1024 || !placed("takibi") || !placed("banana") ||
        !placed("ape_09") || !placed("ape_10")) return 0;
    name32(fine[0], "ape_ext_sos2_b");
    name32(fine[1], "ape_nrm_std_b");
    for (unsigned i = 0; i < COUNT(cooking); ++i)
        for (s32 j = 0; j < cooking[i].count; ++j)
            if (!motion_exists(cooking[i].verbs[j])) return 0;
    for (unsigned i = 0; i < COUNT(across); ++i) {
        const struct Guest *m = &campers[i];
        const struct Profile *driver = profile_of(m->copy);
        struct Profile *row = profile_of(m->name);
        if (!driver || driver->number != m->portrait || !row || row == driver ||
            row->number != m->number || !same(row->process, "default")) return 0;
        /* Let the climber see both sides of the fire before the campers
         * hear footsteps. Inside that ring, react before the net can reach. */
        row->alert_dist = i ? 58 : 52;
        row->near = 40;
        row->alert_delay = .15f;
        row->alert_look = .2f;
        for (unsigned j = 0; j < COUNT(row->sight); ++j)
            if (row->sight[j] > 60) row->sight[j] = 60;
        /* On a return visit a lone camper skips the exchange. */
        int alone = D_00649910[0xcc + campers[1-i].number];
        across[i] = &cooking[i * 2 + !alone];
    }
    return 1;
}

const struct Place campfire = {
    .id = campfire_id, .tick = "faces", .stage = "toyhouse", .area = "toyhouse_c",
    .points = camp_marks, .guests = campers, .prepare = camp_ready,
    .after = "new_ent('Monkey',{name='ape_toy_camp1',tag_name='ape_toy_camp1'})\n"
             "new_ent('Monkey',{name='ape_toy_camp2',tag_name='ape_toy_camp2'})"
};

/* Only the added actors ask for these keys in these rooms. Keep the game's
 * NormalProcess in charge of interrupts, searches, fleeing and coming back. */
AE3_WRAP(const struct Cue *, func_0030C8E8, (void *table, const char *key)) /* ActionSequences_find */
{
    const struct Cue *original = AE3_NEXT(func_0030C8E8)(table, key);
    if (!key) return original;
    if (same(key, "ape_spa_08_idle") || same(key, "ape_spa_08_esc") || same(key, "ape_spa_09_init"))
        return hall_action(key, original);
    if (same(key, "ape_wod_11_init") || same(key, "ape_wod_12_init"))
        return film_action(key, original);
    if (!original && same(key, "ape_ara_13_idle"))
        return deck_action();
    if (!original && same(key, "ape_cty_late_init"))
        return aisle_action();
    /* After an alarm NormalProcess switches from init to idle. Walk
     * back to the same side of the fire before resuming the routine. */
    if (!original && (same(key, cooking[0].name) || same(key, "ape_toy_camp1_idle")) && in_play(&campfire))
        return cooking;
    if (!original && (same(key, cooking[2].name) || same(key, "ape_toy_camp2_idle")) && in_play(&campfire))
        return cooking + 2;
    return original;
}

/* The guest of this area. The number belongs to nobody else. */
static const struct Role *current;
static int is_current(const struct Ape *b) { return current && b->row->number == current->guest->number; }

/* The base has put a copy of a local monkey's row into the table of this area. Leave out what its pattern does with
 * the things of its own place. */
struct Profile *cast(const struct Role *role)
{
    current = NULL;
    struct Profile *s = profile_of(role->guest->name);
    if (!s || func_0036EED0() < 192 * 1024) return NULL;
    name32(s->options, "");
    for (unsigned i = 0; i < COUNT(s->escape); ++i)
        name32(s->escape[i], "");
    current = role;
    return s;
}

void motion(struct Normal *p, const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    p->task = func_0030C15C(p->body, key, 1.0f, 0.0f);
}

/* Asks what the guest does now to stop at once. In a leap that takes until the feet are on the ground. */
static int finishing;
int ended(struct Normal *p)
{
    if (!p->task) return 1;
    /* A deferred stop already advanced the child, including a jump. */
    finishing = !(u8)func_003161B8(&p->task, 0, 0, 1);
    return !finishing;
}

/* Lend only NormalProcess's calm step to the role. Its child stays in the
 * game's task slot, so an interrupt, a net or death destroys it normally. */
int west_calm(struct Normal *p, s32 stop) /* see hooks.c. Zero: not one of these guests */
{
    const struct Role *role = current;
    if (!is_current(p->body) || stop || (p->hit && !role->handles_hit) || (u8)func_00317714(p->body))
        return 0;

    static const _Alignas(16) char name[32] = "player";
    const u8 *player = func_0020B150(name);
    const u8 *body = hero_body(player);
    if (!body) return 1;
    struct Hero hero = {*(const struct Vec *)(player + 0x30), *(const struct Vec *)(body + 0xe0)};
    finishing = 0;
    role->idle(p, &hero);
    if (p->task && !p->hit && !finishing) func_003161B8(&p->task, 0, 0, 0);
    return 1;
}

/* StageCatching can start the pose directly, without a clearStage command.
 * Hide before the player is repositioned, even if entity updates are paused. */
AE3_WRAP(void *, func_00207CA0, (void *field, s32 pose)) /* StageClearing_create */
{
    if (current && pose && playable()) {
        _Alignas(16) char name[32];
        name32(name, current->guest->name);
        const u8 *e = func_0020B150(name);
        struct Ape *b = e ? *(struct Ape **)(e + 0x60) : NULL;
        if (b && is_current(b)) {
            func_0027651C(b->model, 0);
            b->gone = 1;
        }
    }
    return AE3_NEXT(func_00207CA0)(field, pose);
}
