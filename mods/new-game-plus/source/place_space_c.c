#include "way_space_c.h"
#include "borrow.h"
#include "guests_west.h"

/* The director already carries the megaphone. His two waiting gestures are next door. */
static int on_set(const char *area) { return is_here(&hall, area) && (guest_run() || !D_00649910[0xcc + 320]); }
const struct Source director = {
    on_set, NULL, NULL,
    "/stage/space_d/character.pck.sz", "/stage/space_d/character.pck", "/stage/space_d", "character", 3, 1400000,
    {{"ape_dir_wat1_b", "i3m", 8812}, {"ape_dir_wat2_b", "i3m", 5384}, {"ape_dir_atk_b", "i3m", 21748}}
};

/* The robot loads its eight displays on mounting and releases them on
 * dismount. Its boost gauge (slot 1) uses the counter's corner. Let both
 * displays update normally and remove only this picture's counter sprites. */
struct RobotHud { u8 other[0x44]; void *layouts[8]; };
struct CounterHud { void *layout; };
extern const struct RobotHud *D_006AFB14;
extern const struct CounterHud *D_00692004;
extern void func_0038DA5C(void *, s32); /* Layout_clearFlags */

AE3_ON(before_picture, (void))
{
    if (!D_006AFB14 || !D_006AFB14->layouts[1] || !D_00692004 || !D_00692004->layout) return;
    if (!in_play(&hall)) return;
    func_0038DA5C(D_00692004->layout, 8); /* SPRITE_DRAWN_NOW */
}

static int entrance(void)
{
    return placed("load_BtoC") && placed("player_b4");
}

static int ready(void)
{
    char tag[] = "panel_A1";
    if (!model_exists("a_spc_c_panel1") || !placed("load_CtoB") || !placed("player_clear") ||
        !placed("player_default") || !placed("player_c1") || !placed("player_c2") || !placed("player_c3"))
        return 0;
    for (tag[6] = 'A'; tag[6] <= 'I'; ++tag[6])
        for (tag[7] = '1'; tag[7] <= '7'; ++tag[7])
            if (!placed(tag))
                return 0;
    /* The pilot uses the robot's own behavior until it ejects him. */
    waiting_motions("ape_spa_07_a", 361, "ape_nrm_looklb_b", "ape_nrm_lookf_b");
    waiting_motions("ape_spa_09", 320, "ape_dir_wat1_b", "ape_dir_wat2_b");
    /* The director also listens behind him while he calls to the scientist. */
    struct Profile *scientist = profile_of("ape_spa_08");
    if (scientist && scientist->number == 319) {
        scientist->alert_delay = .3f;
        scientist->near = 45;
        scientist->alert_dist = 120;
    }
    struct Profile *director_row = profile_of("ape_spa_09");
    if (director_row && director_row->number == 320) {
        director_row->alert_delay = .2f;
        director_row->alert_look = .2f;
        director_row->near = 68;
        director_row->alert_dist = 120;
        director_row->angle = 160;
        if (same(director_row->escape[0], "melee_slow") && motion_exists("ape_dir_atk_b"))
            name32(director_row->escape[0], "meg_pho_slow"); /* same megaphone as ape_spa_31 */
    }
    return placed("ngp_lab_station");
}

/* The unused mark for the scientist is on sw_yuka. Put the new guest
 * beside it and face the entrance. Keep the disc's itch and yawn, but
 * let him check the switch between them with a real turn. */
static const struct Point starts[] = {
    {.name = "ngp_lab_station", .x = -32, .y = 30, .z = -748},
    {.name = "player_clear", .x = -100, .y = 31, .z = 451},
    {0}
};
static const _Alignas(16) char call[][32] = {"ape_nrm_lookrb_b", "ape_dir_wat1_b", "ape_dir_wat2_b"};
static const _Alignas(16) char watch[][32] = {"ape_nrm_lookf_b", "ape_dir_wat2_b"};
static const struct Cue marks[2] = {
    {.name="ape_spa_09_init", .place={-10,30,-658}, .direction={-.237f,0,-.972f},
     .verbs=call, .count=COUNT(call), .next=(const struct Cue *const[]){marks+1}, .links=1, .flags=IN_ORDER},
    {.name="ngp_robot_watch", .place={-34,30,-633}, .direction={.153f,0,.988f},
     .verbs=watch, .count=COUNT(watch), .next=(const struct Cue *const[]){marks}, .links=1}
};
const struct Cue *hall_action(const char *name, const struct Cue *original)
{
    if (!in_play(&hall)) return original;
    if (same(name, "ape_spa_08_esc")) {
        /* Run out along the west aisle, then across to the director's
         * end of the room. Let the normal chase choose his next move. */
        static const struct Cue end = {.name="ngp_lab_aisle", .place={-34,30,-633,1}, .flags=8};
        static const struct Cue *const corridor[] = {&end};
        static const struct Cue aisle = {
            .name="ape_spa_08_esc", .place={-48,30,-702,1}, .flags=8, .next=corridor, .links=1
        };
        return &aisle;
    }
    if (same(name, "ape_spa_08_idle")) {
        static struct Cue station;
        static const struct Cue *const back[] = {&station};
        static const _Alignas(16) char inspect[][32] = {"ape_nrm_lookf_b"};
        static const struct Cue panel = {
            .name="ngp_check_switch", .place={-32,30,-748}, .direction={.93f,0,-.37f},
            .verbs=inspect, .count=COUNT(inspect), .next=back, .links=1
        };
        static const struct Cue *const choices[] = {&station, &panel};
        if (!original || original->count != 2 || !original->verbs ||
            !same(original->verbs[0], "ape_nrm_kayui_b") || !same(original->verbs[1], "ape_nrm_yawn_b"))
            return original;
        station = *original;
        station.place = panel.place;
        station.direction = (struct Vec){.12f,0,.993f};
        station.flags = 0; /* the disc point skips its turn */
        station.next = choices;
        station.links = COUNT(choices);
        return &station;
    }

    /* Call across to the scientist, then walk to the edge to watch the
     * robot. After the alarm, or without his colleague on arrival, he
     * reverts to his regular patrol and the two megaphone gestures. */
    if (original || (!guest_run() && D_00649910[0xcc + 319]) || !is_borrowed(&director) || !motion_exists("ape_nrm_lookrb_b")) return original;
    return marks;
}

/* The robot creates its rider. Its two names are the mounted and dismounted
 * profiles of one monkey. Never change the Western's byte at 318. */
static const struct Guest crew[] = {
    {"ape_spa_07", "ape_spa_07_a", 361, 318, 343, "黄", "ape_nrm_safe_b", "ape_nrm_kusyami_b", "4/3"},
    {"ape_spa_08", NULL, 319, 319, 272, "白", "ape_nrm_lookf_b", "ape_nrm_lookf_b", "7/2", .alert_look=.5f},
    {"ape_spa_09", NULL, 320, 320, 342, "無", "ape_dir_wat2_b", "ape_dir_wat2_b", "8/8", .alert_look=.5f},
    {0}
};

const struct Door hall_door = {
    .place = &hall, .area = "space_b", .instead = "space_g", .redirect = "warp_BtoC", .prepare = entrance,
    .filter = "return function(k,t)\n"
              " if k=='ChangeArea' and t.box_name=='load_BtoC' and t.next_area_name=='space_g' then\n"
              "  t.name='warp_BtoC' t.next_area_name='space_c' t.next_spawn_name='player_c1'\n"
              " end return true end",
};

const struct Place hall = {
    .id = hall_id, .tick = "hall", .stage = "space", .area = "space_c", .guests = crew, .points = starts,
    .after = "local letters={'A','B','C','D','E','F','G','H','I'}\n"
             "for row=1,7 do for col=1,9 do\n"
             " local p='panel_'..letters[col]..row\n"
             " new_ent('Collidable',{name=p,tag_name=p,model_name='a_spc_c_panel1'})\n"
             "end end\n"
             "new_ent('Monkey',{name='ape_spa_08',tag_name='ngp_lab_station'})\n"
             "new_ent('Monkey',{name='ape_spa_09',tag_name='ape_spa_09'})",
    .prepare = ready, .back = &(const struct Back){"space_b", "player_b4"},
    .old_door = &ring_door, .begin = hall_begin, .step = hall_step, .death = hall_death,
    .open_riddle = hall_unfinished,
    .flags = {"enter_space_c", "monkeyrobot_space_c", "sw_kabe_spc_c"}
};
