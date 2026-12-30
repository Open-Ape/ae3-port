#include "calls.h"
#include "charger.h"
#include "tank.h"
#include "village.h"
#include "wheel.h"

#include "way_space_c.h"

#define AT "ngp_phone"
#define PHONE(p, stage_, area_, x_, y_, z_)                                                 \
    static const struct Point p##_at[] = {{.name = AT, .x = x_, .y = y_, .z = z_}, {0}};    \
    const struct Place p = {.id = p##_id, .tick = "aki", .stage = stage_, .area = area_, .points = p##_at};

/* The point of a blue phone lies 4.5 below the floor, as for every one of the game. On the floor it hangs too high for the hoop. */
PHONE(tel_halloween, "halloween", "halloween_b", -262, -4.5f, 25)
PHONE(tel_studio, "studio", "studio_e", 55, -56.5f, 380)
PHONE(tel_western, "western", "western_b", 20, 0.8f, 240)
PHONE(tel_edotown, "edotown", "edotown_d", 0, -66.8f, 280)
const struct Place calls = {.id = calls_id, .tick = "aki", .stage = "space", .area = "space_b"};

static int ninja(void) { return *(s32 *)(D_00649910 + 0x28) == 2; }

/* The ring leads into the robot hall this time. */
static int hall_is_open(void) { return enabled(&hall) && prepare_door(&hall_door); }
static int before_the_hall(const f32 *hero) { return near(hero, 0, 200, 394, 60); } /* door2 */

/* The ring is safe for a call once the studio's own shutdown scene has
 * finished. Only the return from the one dark studio qualifies. */
static int first_studio(void)
{
    const char *rooms[] = {"space_d", "space_e", "space_f", "space_g"};
    char key[] = "sw_kabe_clear_spc_d";
    int done = 0;
    for (unsigned i = 0; i < COUNT(rooms); ++i, ++key[sizeof key - 2])
        if (number_of(key)) {
            if (!same(area_before(), rooms[i])) return 0;
            done = 1;
        }
    return done;
}
static int back_in_ring(const f32 *hero) { (void)hero; return 1; }

/* A handle that cannot be reached: aim at it from afar. */
static int parasol_is_shut(void) { return !solved(&palace, 0); }

/* Aki explains her machine at the first of the three that is met. */
#define MACHINE(p, borrow_) {&p, "ngp_energy_tel", .borrow = borrow_, .once = ONCE_ENERGY, .now = charger_present, \
                             .pages = {{434}, {436}, {437}, {438}, {439}, {440}}},

/* What else was recorded and never heard has no row: Aki and the station (450 to 453), trouser colours in ciscocity_d (468, 469,
 * 464, 465, 477) and plane_d (480, 481), the car of bay_b (201 to 206), the knight (276, 277, 282, 283). The plan (4.7) says why. */
const struct Call call_sites[] = {
    {&tel_halloween, AT, .borrow = 1, .pages = {{498}, {499}}},
    {&tel_studio, AT, .borrow = 1, .pages = {{470}, {471}, {472}}},
    {&tel_western, AT, .borrow = 1, .pages = {{570}, {571}, {569}}},
    {&tel_edotown, AT, .now = ninja, .pages = {{130, 132}, {131, 133}}},
    {&wheel, "p02", .now = wheel_present, .pages = {{224}, {225}, {226}, {227, 230}, {228, 231}, {229, 232}}},
    MACHINE(energy, 0)
    MACHINE(energy_hong, 0)
    MACHINE(energy_toy, 1)
    /* The game explains the tank in the field behind the gate, which only the tank can break. So its call comes here too. */
    {&tank, "ngp_tank_tel", .borrow = 1, .now = tank_story, .text = "tel_text_022", .from = "snowfesta_f", .told = &tank_told},
    {&palace, "ngp_tel", .borrow = 1, .now = parasol_is_shut, .pages = {{170}}},
    {&calls, .once = 1 + HEARD_STUDIO, .now = first_studio, .begins = back_in_ring, .pages = {{517}, {518}}},
    {&calls, .once = ONCE_567, .now = hall_is_open, .begins = before_the_hall, .pages = {{567}}},
    {0}
};
