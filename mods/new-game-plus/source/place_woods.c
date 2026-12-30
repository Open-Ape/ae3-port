#include "borrow.h"
#include "guests_west.h"

extern const struct Place meadow;
static const struct Guest team[] = {
    {"ape_wod_11", NULL, 368, 368, 392, "黄", "ape_nrm_lookl_b", "ape_nrm_lookl_b", "5/4", .alert_look=.9f},
    {"ape_wod_12", NULL, 369, 369, 393, "黄", "ape_nrm_jmp_b", "ape_nrm_lookl_b", "5/5", .alert_look=.9f},
    {0}
};
static const struct Guest guard[] = {
    {"ape_wod_09", "ape_wod_09_a", 366, 366, 51, "黄", "ape_nrm_jmp_b", "ape_nrm_jmp_b", "5/6", .alert_look=.5f},
    {0}
};
/* Keep the unused initial actions at the film crew's own marks. The
 * shorter recording1/reflect1 poses hold the equipment during a take.
 * The full movements come from the same set, as in studio_g. */
const struct Cue *film_action(const char *name, const struct Cue *original)
{
    static _Alignas(16) char actions[2][3][32];
    static struct Cue takes[2];
    static const struct Cue *const again[] = {takes, takes + 1};
    int i = same(name, "ape_wod_12_init");
    if (!original || !in_play(&meadow) || !original->verbs || original->count != 1 ||
        !same(original->verbs[0], i ? "ape_ext_reflect1_b" : "ape_ext_recording1_b"))
        return original;
    /* Start with the pose of the original take, then follow the camera. */
    char (*verbs)[32] = actions[i];
    name32(verbs[0],original->verbs[0]);
    name32(verbs[1],i ? "ape_ext_reflect_b" : "ape_ext_recording_b");
    /* An ordinary sideways glance lowers the boom to the grass. Both
     * recording takes turn his head with the microphone still raised. */
    if (i) name32(verbs[2],"ape_nrm_lookl_b");
    if (!motion_exists(verbs[1]) || (i && !motion_exists(verbs[2]))) return original;
    struct Cue *cue = &takes[i];
    *cue = *original;
    if (i) {
        /* Leave the shot from the camera operator to Red clear as
         * she crosses the meadow. Follow her with the reflector. */
        cue->place = (struct Vec){-628,102,373,1};
        cue->direction = (struct Vec){-.566f,0,.824f,1};
    } else {
        /* Keep the microphone operator out of the camera's escape line. */
        cue->place = (struct Vec){-690,102.6f,418,1};
        cue->direction = (struct Vec){.988f,0,.15f,1};
    }
    cue->verbs = verbs;
    cue->count = i ? COUNT(actions[i]) : 2;
    cue->flags &= ~IN_ORDER;
    cue->next = &again[i];
    cue->links = 1;
    return cue;
}

static int between_takes(void)
{
    /* Walk and listen at the camera operator's pace. */
    EACH_APE(m, &meadow) {
        struct Profile *row = profile_of(m->name);
        if (row && row->number == m->number) {
            row->walk = 15;
            row->alert_delay = .7f;
        }
    }
    waiting_motions("ape_wod_11", 368, "ape_ext_recording1_b", "ape_ext_recording_b");
    waiting_motions("ape_wod_12", 369, "ape_ext_reflect1_b", "ape_nrm_lookl_b");
    return 1;
}
static int on_patrol(void)
{
    struct Profile *guard_row = profile_of("ape_wod_09_a");
    if (guard_row && guard_row->number == 366)
        guard_row->alert_delay = .4f; /* both sentries at this crossing */
    waiting_motions("ape_wod_09_a", 366, "ape_nrm_lookl_b", "ape_nrm_lookr_b");
    return 1;
}
static const struct Point lighting[] = {
    {.name="ape_wod_12", .x=-628, .y=102, .z=373, .replace=1},
    {.name="ape_wod_11", .x=-690, .y=102.6f, .z=418, .replace=1},
    {0}
};
const struct Place meadow = {
    .points = lighting,
    .id = meadow_id, .tick = "faces", .stage = "woods", .area = "woods_a", .guests = team, .prepare = between_takes,
    .after = "new_ent('Monkey',{name='ape_wod_11',tag_name='ape_wod_11'})\n"
             "new_ent('Monkey',{name='ape_wod_12',tag_name='ape_wod_12'})"
};
const struct Place grove = {
    .id = grove_id, .tick = "faces", .stage = "woods", .area = "woods_b", .guests = guard, .prepare = on_patrol,
    /* No aircraft releases the pilot here. Use the dismounted guard at
     * the same mark, bypassing the empty loop in ape_wod_09_init. */
    .after = "new_ent('Monkey',{name='ape_wod_09_a',tag_name='ape_wod_09'})"
};

/* The meadow already gives the two crew members their own looping actions,
 * but only the film set in woods_d supplies the motions those actions play. */
static int filming(const char *area) { return is_here(&meadow, area); }
const struct Source film_crew = {
    filming, NULL, &meadow,
    "/stage/woods_d/character.pck.sz", "/stage/woods_d/character.pck", "/stage/woods_d", "character", 4, 600000,
    {{"ape_ext_recording1_b", "i3m", 3816}, {"ape_ext_reflect1_b", "i3m", 4132},
     {"ape_ext_recording_b", "i3m", 9616}, {"ape_ext_reflect_b", "i3m", 13196}}
};

/* Across town from the film crew, the cinema still has two audience
 * marks. The first has its own opening route, just like plane_c's #222.
 * Only the clothes are missing from this room's character package. */
extern const struct Place audience;
static int at_cinema(const char *area) { return is_here(&audience, area); }
const struct Source audience_clothes = {
    at_cinema, NULL, &audience,
    "/stage/toyhouse_c/character.pck.sz", "/stage/toyhouse_c/character.pck", "/stage/toyhouse_c", "character", 3, 1600000,
    {{"ape_slm_shirt_c", "tm2", 17472}, {"ape_slm_body_c", "i3r", 113141}, {"ape_nrmy_pants_b", "i3r", 27306}}
};

static const struct Guest spectators[] = {
    {"ape_cty_20", NULL, 566, 566, 222, "黄", "ape_nrm_safe_b", "ape_ext_popeat_c", "6/20", "ape_cty_07"},
    {"ape_cty_late", NULL, 567, 567, 28, "黄", "ape_nrm_wlk_b", "ape_nrm_piyo1_b", "6/21", "ape_cty_07"},
    {0}
};

/* From the aisle the latecomer watches the screen, then turns to ask
 * about the seat. These are opening actions only. After an alarm both
 * spectators can flee or wander without a return trip onto the sofa. */
static const _Alignas(16) char screen[][32] = {"ape_nrm_lookr_b"};
static const _Alignas(16) char seat[][32] = {"ape_nrm_lookf_b"};
static const struct Cue aisle[2] = {
    {.name="ape_cty_late_init", .place={-121.5f,-13.05f,93.98f,1}, .direction={0,0,1,1},
     .verbs=screen, .count=COUNT(screen), .next=(const struct Cue *const[]){aisle+1}, .links=1},
    {.name="ngp_ask_for_seat", .place={-121.5f,-13.05f,93.98f,1}, .direction={.9915f,0,-.1304f,1},
     .verbs=seat, .count=COUNT(seat), .next=(const struct Cue *const[]){aisle}, .links=1}
};
const struct Cue *aisle_action(void)
{
    if (!in_play(&audience) || D_00649910[0xcc + 566]) return NULL;
    return aisle;
}

/* The performer is the room's only profile. Work on the two private
 * copies only. Swap out his moustache, beard, cane and counterattacks
 * for the popcorn eater and a dismounted city driver (#28). */
static int take_seats(void)
{
    static const u8 eating[10] = {0,22,33,44,70,120,128,120,128,120};
    static const u8 watching[10] = {0,20,40,50,80,180,160,180,180,180};
    if (!is_borrowed(&audience_clothes) || func_0036EED0() < 384 * 1024 ||
        !motion_exists("ape_ext_popeat_c") || !motion_exists(screen[0]) || !motion_exists(seat[0]))
        return 0;
    EACH_APE(m, &audience) {
        struct Profile *row = profile_of(m->name);
        if (!row || row->number != m->number) return 0;
        int snack = m->number == 566;
        name32(row->parts[0], snack ? "ape_slm_body_c" : "ape_nrm_body_b");
        name32(row->parts[1], snack ? "ape_nrm_head_b" : "ape_nrm_heru_b");
        name32(row->parts[2], snack ? "ape_nrm_heru_b" : "ape_nrm_head_b");
        name32(row->parts[3], snack ? "EmptyStrings32" : "ape_nrmy_pants_b");
        for (unsigned i = 4; i <= 6; ++i) name32(row->parts[i], "EmptyStrings32");
        name32(row->parts[7], "ape_nrmy_eye_b");
        name32(row->parts[8], snack ? "ape_ext_r_popcorn_c" : "EmptyStrings32");
        name32(row->hand_event, "EmptyStrings32");
        name32(row->guard, "EmptyStrings32");
        name32(row->net, "EmptyStrings32");
        name32(row->escape[0], snack ? "banana_fast" : "melee_fast");
        name32(row->escape[1], snack ? "leap_rare" : "melee_fast");
        name32(row->escape[2], "EmptyStrings32");
        row->stamina = snack ? 16 : 12;
        row->regain = snack ? 4 : 1;
        row->mentality = snack ? 19 : 24;
        row->recover = snack ? 1 : 12;
        row->parry = snack ? 62 : 48;
        row->walk = snack ? 17 : 20;
        row->run = 63;
        row->accel = snack ? 2 : 1.5f;
        row->angle = 130;
        row->height = 80;
        row->interval = snack ? 1.6f : .7f;
        row->alert_delay = snack ? 1 : .7f;
        row->alert_dist = snack ? 128 : 125;
        row->alert_look = snack ? .5f : .9f;
        const u8 *range = snack ? eating : watching;
        _Static_assert(COUNT(eating) == COUNT(row->sight) && COUNT(watching) == COUNT(row->sight), "cinema sight bands");
        for (unsigned i = 0; i < COUNT(row->sight); ++i) row->sight[i] = range[i];
    }
    return 1;
}

/* Seat backs at the unused ape_06 mark hide a whole catch. Give the end
 * of that row its own name so a missing placement cannot fall back there. */
static const struct Point row_end[] = {
    {.name="ape_cty_late", .x=-121.5f, .y=-13.05f, .z=93.98f},
    {0}
};
const struct Place audience = {
    .points = row_end,
    .id = audience_id, .tick = "faces", .stage = "ciscocity", .area = "ciscocity_c",
    .guests = spectators, .prepare = take_seats,
    .after = "new_ent('Monkey',{name='ape_cty_20',tag_name='ape_cty_20'})\n"
             "new_ent('Monkey',{name='ape_cty_late',tag_name='ape_cty_late'})"
};
