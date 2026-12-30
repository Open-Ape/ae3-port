#include "tunnel.h"
#include "wheels_tomo_d.h"
#include "rider_tomo_d.h"
#include "guests_west.h"
#include "calls.h"
#include "wheel.h"

static const struct Point points[] = {
    /* Nothing under the place stops a fall. The original kills at -1000 only. */
    {.name = "vol_ngp01", .x = 200, .y = -250, .z = -450, .shape = 1, .width = 1700, .height = 100, .depth = 3700, .lines = {"fall"}},
    {.name = "player_clear", .x = -127, .z = -1390, .rotation = {0, 1, 0, 0}},
    /* The shaft has gaps of 88 and 86. A jump carries 60. These two rest. */
    {.name = "ngp_shaft1", .x = 184, .y = 64, .z = -1712},
    {.name = "ngp_shaft2", .x = 431, .y = 64, .z = -1712},
    /* What the first wheel brings out. No moving block passes here. The widest gap left is 49. */
#define STEP(n, X, Z) {.name = "ngp_step" #n, .x = X, .z = Z}
    STEP(1, 0, 384), STEP(2, 0, 352), STEP(3, 0, 272), STEP(4, 0, 240), STEP(5, -16, 144), STEP(6, -16, 96), STEP(7, -16, 64),
#undef STEP
    /* On the right of the first fan's lip. Leave the centre free for the jump in either direction. */
    {.name = "sw_hero2", .x = FAN_WHEEL_X, .z = FAN_WHEEL_Z, .replace = 1},
    {.name = "ngp_blades1", .y = 104, .z = -204},
    {.name = "ngp_blades2", .x = -128, .y = 104, .z = -623},
    /* Where a moving block will be next. */
#define COIN(n, X, Z) {.name = "item_ngp0" #n, .x = X, .y = 8, .z = Z, .lines = {"chip1"}}
    COIN(1, 16, 120), COIN(2, 112, 144), COIN(3, -88, 192), COIN(4, 48, 232), COIN(5, -96, 288),
#undef COIN
    {.name = "ape_tom_15", .x = RIDER_X, .y = RIDER_Y, .z = RIDER_Z},
    {0}
};

/* The start points in the order of the way, and the four parts between them. */
static const char starts[][16] = {"player_d1", "player_default", "revive_d00", "revive_d01_b", "revive_d01", "revive_d02",
                                  "revive_d03", "revive_d03_b", "revive_d04", "player_d2"};
static const struct Part { int from; char ahead[16], back[16]; } parts[] = {
    {3, "revive_d01", "revive_d00"},     /* the hall of the moving blocks */
    {5, "revive_d02", "revive_d01_b"},   /* the fans */
    {6, "revive_d03", "revive_d02"},     /* the belts */
    {9, "player_d2", "revive_d04"},      /* the shaft */
};
static int losses[COUNT(parts)], part, from_factory;

static void tunnel_begin(void)
{
    for (unsigned i = 0; i < COUNT(parts); ++i) losses[i] = 0;
    part = -1;
    from_factory = 0;
}

static int inside(void) { return enabled(&tunnel) && playable() && same(func_00207F78(), tunnel.area); }
static int unfinished(void) { return !solved(&tunnel, crossed); }

static void finish(void)
{
    if (!unfinished()) return;
    solve(&tunnel, crossed);
    grant_mark(REWARD_TUNNEL);
}

static void tunnel_leaves(const char *area, const char *spawn)
{
    if (!inside() || unbuilt(&tunnel)) return;
    if (from_factory ? same(area, "tomo_c") && same(spawn, "player_c2")
                     : same(area, "tomo_e") && same(spawn, "player_e1"))
        finish();
}

static int part_at(const f32 *at)
{
    if (at[2] > 0) return 0;
    if (at[2] > -740) return 1;
    if (at[2] > -1330) return 2;
    return at[0] > 100 ? 3 : -1;         /* -1: the stairs, nothing to fall from */
}

static int idle(void)
{
    return !*func_004D60D0() && !(u8)func_0037D360() && !call_is_on();
}

/* The other yellow-trousered passenger, tomo_b's ape_tom_05, watches a
 * half circle. Keep the quieter approaches distinct from running and jumping. */
static f32 rider_alert;
static u16 signal[2];
static int showing_signal;

extern s32 func_001651E4(u16 *); /* EffectHandle_isAlive */
extern u8 *func_001652A8(u16 *); /* EffectHandle_placement */

/* The stock exclamation starts at the lamp but stays at that position.
 * Follow the lamp on the moving block, only for this particular effect. */
static void follow_lamp(struct Ape *ape)
{
    u16 *lamp = (u16 *)((u8 *)ape->parts + 0xd6);
    u16 *mark = lamp + 2;
    if (signal[0] != mark[0] || signal[1] != mark[1] || !func_001651E4(mark)) {
        showing_signal = 0;
        return;
    }
    if (func_001651E4(lamp)) {
        u8 *from = func_001652A8(lamp), *to = func_001652A8(mark);
        if (from && to) copy_bytes(to + 0x30, from + 0x30, sizeof(struct Vec));
    }
}

static void rider_sight(void)
{
    static const f32 sight[] = {0, 18, 100, 150, 200};
    struct Profile *row = profile_of(rider[0].name);
    rider_alert = 0;
    showing_signal = 0;
    if (!row || row->number != rider[0].number) return;
    row->near = 50;
    row->angle = 180;
    copy_bytes(row->sight, sight, sizeof sight);
    for (unsigned i=COUNT(sight); i<COUNT(row->sight); ++i) row->sight[i]=280;
    row->alert_dist = 200;
    row->alert_delay = row->alert_look = 0.2f;
}

extern u8 func_003167BC(void *);  /* senses_seesEnemy */
extern void func_00317F60(void *); /* monkeyBody_showExclamation, including the voice */

/* !snap_stay waits for a release before it yields to the usual notice
 * process. Show the same signal on sight without breaking the ride. */
static void rider_notice(const f32 *at)
{
    static const _Alignas(16) char name[32] = "ape_tom_15";
    const u8 *entity = func_0020B150(name);
    struct Ape *ape = entity ? *(struct Ape **)(entity + 0x60) : NULL;
    if (!ape || ape->gone || !ape->row || ape->row->number != rider[0].number ||
        !ape->model || !ape->parts || !ape->senses || !*ape->senses) {
        rider_alert = 0;
        showing_signal = 0;
        return;
    }
    if (showing_signal) follow_lamp(ape);
    if (func_003167BC(ape->senses)) {
        if (rider_alert <= 0) {
            if (ape->mood != 0 && ape->mood != 1) return;
            func_003103A8(ape, 2);
            func_00317F60(ape);
            copy_bytes(signal, (u8 *)ape->parts + 0xda, sizeof signal);
            showing_signal = 1;
        }
        /* SnapStay plants his feet on the moving block. Let him turn
         * toward the hero without detaching him from that platform. */
        f32 x = at[0] - ape->model->pos.x, z = at[2] - ape->model->pos.z;
        if (ape->mood == 2 && ape->turn && !ape->gadget && x*x + z*z > 25)
            ((u8 *)ape->turn)[0x80] = 1; /* MonkeyLookTurn, as in giveUpSearch */
        rider_alert = ape->row->interval;
    } else if (rider_alert > 0) {
        rider_alert -= D_00635488;
        if (rider_alert <= 0 && ape->mood == 2) func_003103A8(ape, 0);
    }
}

static void tunnel_step(void)
{
    if (!inside()) return;
    if (unbuilt(&tunnel)) {
        /* A setup failure can occur before ready(). Wait for a free command slot. */
        static const _Alignas(16) char ways[2][2][32] = {{"tomo_e", "player_e1"}, {"tomo_c", "player_c2"}};
        int side = same(area_before(), "tomo_e");
        if (idle()) func_002082CC(ways[side][0], ways[side][1]);
        return;
    }
    const u8 *hero = func_00221644();
    if (hero) {
        const f32 *at = (const void *)(hero + 0x30);
        part = part_at(at);
        fans_step(at);
        if ((part == 0 || rider_alert > 0 || showing_signal) && hero_free(hero_body(hero)) && idle()) rider_notice(at);
        /* A jump over the pit is not yet a landing on the exit. */
        if (!from_factory && unfinished() && at[0] >= 474 && at[1] >= 63 && at[1] <= 65 &&
            at[2] >= -1764 && at[2] <= -1660) {
            const u8 *body = hero_body(hero);
            if (body && !*(const s32 *)(body + 0x84c)) finish();
        }
    }
}

/* StageDeath_chooseField has not refilled energy or rebuilt the area yet. */
static void tunnel_death(int last, const void *death)
{
    static const _Alignas(16) char key[32] = "player_spawn_tag";
    if (!inside()) return;
    int n = part;
    part = -1;
    if (last) return;
    /* DEATH_LOST is a fall. Damage from a blade must not spend a fall. */
    if (unbuilt(&tunnel) || n < 0 || *(const s32 *)((const u8 *)death + 8) != 1 || ++losses[n] < 3) return;
    losses[n] = 0;
    _Alignas(16) char tag[32], old[32] = "";
    func_003714A0(old, func_00271764(), key);
    int at = from_factory ? COUNT(starts) - 1 : 0;
    for (unsigned i = 0; i < COUNT(starts); ++i)
        if (same(starts[i], old)) at = i;
    /* A fall on the approach must not skip a running fan. The near
     * checkpoint has the wheel and its renewable supply of energy. */
    int ahead = at < parts[n].from && !(n == 1 && fans_locked());
    name32(tag, ahead ? parts[n].ahead : parts[n].back);
    func_003714F4(func_00271764(), key, tag);
    ae3_log("Tunnel: third fall in part %d. On to %s.", n, tag);
}

/* A wheel's three models are only in this area's package. */
static int wheels_ready(void)
{
    char step[] = "ngp_step1";
    for (; step[8] <= '7'; ++step[8])
        if (!placed(step)) return 0;
    if (!wheel_motions()) {
        ae3_log("Tunnel: missing wheel motion.");
        return 0;
    }
    /* A replacement point keeps the old rotation, which faces the blocks.
     * Copy only the pier wheel's facing in the live table before setup. */
    static const _Alignas(16) char tags[2][32] = {"sw_hero1", "sw_hero2"};
    struct Tag { char name[32]; f32 position[4], rotation[4]; };
    const struct Tag *pier = func_0027240C(D_00649D60, tags[0]);
    struct Tag *fan = func_0027240C(D_00649D60, tags[1]);
    if (!pier || !fan) {
        ae3_log("Tunnel: missing wheel position.");
        return 0;
    }
    copy_bytes(fan->rotation, pier->rotation, sizeof fan->rotation);
    return model_exists("sw_hero_base") && model_exists("sw_hero_wheel") && model_exists("sw_hero_panel") &&
           placed("ngp_blades1") && placed("ngp_blades2");
}

static int files(void)
{
    return ae3_has_file("stage/tomo_d/area.luc") && ae3_has_file("stage/tomo_d/bg.pck") &&
           ae3_has_file("stage/tomo_d/placeholder.plc") && ae3_has_file("stage/tomo_d/actionseq.asq") &&
           ae3_has_file("stage/tomo_d/character.pck") && ae3_has_file("stage/tomo_d/monkeydb.xml") &&
           ae3_has_file("stage/tomo_d/navigation.pck") && ae3_has_file("stage/tomo_d/monkeytext.bin") &&
           ae3_has_file("stage/tomo_d/area.eff") && ae3_has_file("stage/tomo_d/area.eft") &&
           ae3_has_file("stage/tomo_d/apelodtex.pck") && ae3_has_file("stage/tomo_d/exdb.pck");
}
int tunnel_door_ready(void)
{
    if (!files()) {
        ae3_log("Tunnel: incomplete Japanese room files.");
        return 0;
    }
    int largest = func_0036EED0();
    if (largest < 1048576) {
        ae3_log("Tunnel: need 1048576 free bytes together, have %d.", largest);
        return 0;
    }
    return 1;
}

static int ready(void)
{
    from_factory = same(area_before(), "tomo_e");
    fans_enter(from_factory);
    part = -1;
    for (unsigned i = 0; i < COUNT(starts); ++i)
        if (!placed(starts[i])) return 0;
    if (!rider_ready()) {
        ae3_log("Tunnel: the rider action table was not prepared.");
        return 0;
    }
    rider_sight();
    return tunnel_door_ready() && placed("load_DtoC") && placed("load_DtoE") &&
           placed("seek_DtoC") && placed("seek_DtoE") && placed("load_trans_DtoC") && placed("load_trans_DtoE") &&
           placed("player_clear") && placed("vol_ngp01") && placed("ngp_shaft1") && placed("ngp_shaft2") &&
           model_exists("a_tomo_d_block") && wheels_ready();
}

static void escape(void)
{
    ae3_log("Tunnel: not ready. Using the old way.");
}

#define SHAFT_LINES \
    "new_ent('Collidable',{name='ngp_shaft1',tag_name='ngp_shaft1',model_name='a_tomo_d_block'})\n" \
    "new_ent('Collidable',{name='ngp_shaft2',tag_name='ngp_shaft2',model_name='a_tomo_d_block'})\n"

static int built(void) { return inside() && !unbuilt(&tunnel); }
static const struct OldDoor highway_door = {
    "tomo_c", "player_c2", {2400,345,-2148}, {1995,325,-2148}, .inside = built, .idle = idle
};

const struct Place tunnel = {
    .old_door = &highway_door, .begin = tunnel_begin, .step = tunnel_step,
    .leaves = tunnel_leaves, .death = tunnel_death,
    .id = tunnel_id, .tick = "lost", .stage = "tomo", .area = "tomo_d",
    .world = "<area bgm=\"s_32\" se=\"none\" frameskip=\"false\" note=\"\" name=\"tomo_d\"/>",
    .points = points, .available = files, .prepare = ready, .escape = escape,
    .flags = {"enter_tomo_d"}, .open_riddle = unfinished,
    .guests = rider, .after = SHAFT_LINES WHEEL_LINES RIDER_LINES
};
