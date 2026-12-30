#define AE3_EXACT /* The native jump constructor takes the entire landing vector. */
#include "tunnel.h"
#include "borrow.h"
#include "rider_tomo_d.h"
#include "guests_west.h"

/* The row is the makers' ape_tom_15 of this area: plain body, afro and yellow trousers.
 * ape_tom_14, which the plan names, has another body and no trousers. */
const struct Guest rider[] = {
    {"ape_tom_15", NULL, 555, 297, 297, "黄", "ape_nrm_lookl_b", "ape_nrm_jmp_b", "9/27"},
    {0}
};

/* Each Platform in the first hall uses the same path_value_00 controller.
 * The paths have 48 eased intervals in two seconds, then run backwards.
 * The game supplies the phase. Never predict from time since room entry. */
struct Track {
    _Alignas(16) char name[32];
    f32 x, z, dx, dz;
};
static const struct Track track[] = {
    {"block1_tomo_d",   16,  48,    0,  144},
    {"block2_tomo_d",  144, 144,  -64,    0},
    {"block3_tomo_d",  -48, 192,  -80,    0},
    {"block4_tomo_d",   48, 288,    0, -112},
    {"block5_tomo_d",  -96, 224,    0,  128},
    {"block6_tomo_d",   80, 320, -144,    0},
    {"block7_tomo_d",  112, 288,    0,  112},
    {"block8_tomo_d",  -64, 384,  -80,    0},
    {"block9_tomo_d",    0, 432,  144,    0},
    {"block10_tomo_d", -32, 528,    0, -176}
};
enum { HOME = 5 };

/* SnapStay's task slot owns either its normal pose sequence, a run, or
 * the native jump. The original destructor disposes of all three. */
struct Stay {
    void *table;
    struct Ape *body;
    void *motion;
    s32 result;
    const struct Cue *point;
    u8 pad[12];
    void *anchor;
    u8 pad24[0x4c];
    struct Vec pos, forward;
};
struct Jump {
    u8 pad[0x20];
    struct Vec start, end, direction;
    u8 pad50[4];
    f32 elapsed, delay, duration;
    u8 pad60[0x14], airborne;
};
_Static_assert(__builtin_offsetof(struct Stay, anchor) == 0x20 &&
               __builtin_offsetof(struct Stay, pos) == 0x70, "SnapStay mark");
_Static_assert(__builtin_offsetof(struct Jump, airborne) == 0x74, "jump action");
extern void func_0057A5C0(struct Stay *); /* SnapStay_interact */
extern void func_003150D0(void **, const char *); /* assign the platform mark */
extern void *func_00317A3C(const char *); /* jump config */
extern void *func_0030C280(struct Ape *, u128, void *); /* jump without a preliminary turn */
extern s32 func_003167B0(void *);

static int prepared;
static struct Ride {
    int on, to, previous, running, planted, sampling, side, resume;
    f32 dx, dz, heading, rest, retry, progress, slope;
    struct Jump *jump;
} ride;

static const struct Vec *platform(int n)
{
    const u8 *e = func_0020B130(track[n].name);
    return e ? (const struct Vec *)(e + 0x30) : NULL;
}

static f32 ease(f32 t) { return t*t*(3 - 2*t); }

static void sample(void)
{
    const struct Vec *p = platform(HOME);
    ride.slope = 0;
    if (!p) { ride.sampling = 0; return; }
    f32 progress = (p->x - track[HOME].x) / track[HOME].dx;
    /* At the home stop the controller can dither by a few float
     * units. Do not read a new departure into a stationary block. */
    if (progress < .0001f) progress = 0;
    if (ride.sampling) {
        if (progress > ride.progress) ride.slope = .5f;
        if (progress < ride.progress) ride.slope = -.5f;
    }
    ride.sampling = 1;
    ride.progress = progress;
}

/* Predict only the displacement still to come. At touchdown this is
 * exactly zero even if the controller paused or reversed during flight. */
static f32 advance(f32 seconds)
{
    if (!ride.slope || seconds <= 0) return 0;
    f32 lo = 0, hi = 1;
    for (int i = 0; i < 12; ++i) {
        f32 t = (lo + hi) * .5f;
        if (ease(t) < ride.progress) lo = t;
        else hi = t;
    }
    f32 t = (lo + hi) * .5f + seconds * ride.slope;
    if (t > 1) t = 2 - t;
    /* The far end reverses. The home end holds until restarted. */
    if (t < 0) t = 0;
    return ease(t) - ride.progress;
}

static struct Vec landing(int n, const struct Vec *p, f32 lead)
{
    return (struct Vec){p->x + track[n].dx * lead, p->y, p->z + track[n].dz * lead, 1};
}

static f32 square(f32 x, f32 z) { return x*x + z*z; }

/* The yellow rider runs at 46. His normal jump travels at 1.5 times
 * that speed. Reject a blocked landing and a pass through the hero.
 * Take a sideways exit before going back over the same gap. */
static int choose(const struct Vec *from, const struct Vec *hero,
                  f32 wait, f32 left, struct Vec *goal)
{
    f32 shift = advance(wait), lead = advance(wait + left);
    struct Vec launch = landing(ride.on, from, shift);
    struct Vec threat = *hero;
    if (wait > 0 && square(hero->x - from->x + ride.dx, hero->z - from->z + ride.dz) <= 16*16)
        threat = landing(ride.on, hero, shift);
    f32 hx = threat.x - launch.x, hz = threat.z - launch.z;
    int best = -1, priority = -1;
    f32 score = 0;
    for (int i = 0; i < (int)COUNT(track); ++i) {
        if (i == ride.on) continue;
        const struct Vec *p = platform(i);
        if (!p || square(p->x - hero->x, p->z - hero->z) < 23*23) continue;
        struct Vec pass = landing(i, p, shift);
        if (square(pass.x - launch.x, pass.z - launch.z) > 72*72) continue;
        struct Vec q = landing(i, p, lead);
        f32 dx = q.x - launch.x, dz = q.z - launch.z;
        f32 gap = square(dx, dz);
        if (gap < 14*14 || gap > 60*60) continue;
        f32 clear = square(dx - hx, dz - hz);
        if (clear < 24*24) continue;
        f32 along = (hx*dx + hz*dz) / gap;
        if (along > 0 && along < 1 && square(hx, hz) > 14*14 &&
            square(hx - along*dx, hz - along*dz) < 14*14) continue;
        int rank = along <= 0 ? 2 : clear >= square(hx, hz) ? 1 : 0;
        f32 value = clear - (i == ride.previous ? 700 : 0);
        if (rank > priority || (rank == priority && value > score)) {
            best = i;
            priority = rank;
            /* 00556F98 computes flight time from today's origin. Give
             * it the gap we expect when both feet leave the block. */
            if (goal) {
                *goal = q;
                goal->x = from->x + dx;
                goal->z = from->z + dz;
            }
            score = value;
        }
    }
    return best;
}

static void board(struct Stay *stay, int n)
{
    ride.previous = ride.on;
    ride.on = n;
    ride.dx = ride.dz = 0;
    ride.side = 0;
    ride.rest = .36f;
    ride.jump = NULL;
    func_003150D0(&stay->anchor, track[n].name);
    func_0057A5C0(stay);
    stay->body->model->pos = stay->pos;
    func_0030FFD0(stay->body, NULL);
}

/* The game's jump reads start and end on each update (00557454).
 * Keep his feet on the launch block through the wind-up. Once airborne
 * only lead the destination. The game owns height, pose, sound, timing,
 * landing and the point at which a pending interrupt can take effect. */
static void in_air(struct Stay *stay, const struct Vec *hero, int stop)
{
    struct Jump *jump = ride.jump;
    struct Puppet *model = stay->body->model;
    f32 next = jump->elapsed + D_00635488;
    f32 left = jump->delay + jump->duration - next;
    int launching = !jump->airborne && jump->elapsed < jump->delay + jump->duration;
    if (launching) {
        /* 005572B4 enters 00557454 on the takeoff field. Both advance
         * elapsed. Use the actual clip timing for this last choice. */
        left -= D_00635488;
        jump->start = stay->pos;
        jump->start.x += ride.dx;
        jump->start.z += ride.dz;
        model->pos = jump->start;
        if (!stop && hero && next >= jump->delay) {
            int to = choose(&jump->start, hero, 0, left, NULL);
            if (to >= 0) ride.to = to;
            else {
                /* 0055861C honours stop before takeoff. Let the child
                 * retire normally and pace before winding up again. */
                stop = 1;
                ride.retry = .15f;
            }
        }
    }
    const struct Vec *p = platform(ride.to);
    if (!p) {
        ride.to = ride.on;
        p = &stay->pos;
    }
    struct Vec end = landing(ride.to, p, advance(left));
    if (jump->airborne && left > 0) {
        /* A restart can change the forecast in one field. Spread the
         * correction over the time left, reaching the live mark exactly. */
        f32 keep = left / (left + D_00635488);
        end.x += (jump->end.x - end.x) * keep * keep;
        end.z += (jump->end.z - end.z) * keep * keep;
    }
    jump->end = end;
    if (launching) {
        jump->direction.x = end.x - jump->start.x;
        jump->direction.z = end.z - jump->start.z;
    } else if (!jump->airborne)
        model->pos = *p;
    ((u8 *)model)[0xa1] = 1;
    if (func_003161B8(&stay->motion, 0, 0, stop)) {
        if (stop && launching) {
            ride.jump = NULL;
            return;
        }
        board(stay, ride.to);
    }
}

/* If the hero cuts across the block, run around them. Move along the
 * tangent when the direct path would pass within six units. Keep every
 * step inside the ten-unit circle, six units short of the block's lip. */
static void footwork(struct Ride *next, struct Ape *ape, const struct Vec *centre,
                     const struct Vec *hero, int alarm)
{
    next->running = 0;
    f32 step = ape->row->run * D_00635488;
    if (!hero || step <= 0) return;
    f32 tx = 0, tz = 0;
    if (alarm) {
        f32 x = centre->x - hero->x, z = centre->z - hero->z;
        f32 d = __builtin_sqrtf(square(x, z));
        if (d < 1) {
            x = ride.dx;
            z = ride.dz;
            d = __builtin_sqrtf(square(x, z));
            if (d < 1) { x = 1; z = 0; d = 1; }
        }
        f32 side = ride.side ? 6 : -6;
        tx = (8*x - side*z) / d;
        tz = (8*z + side*x) / d;
    }
    f32 x = tx - ride.dx, z = tz - ride.dz;
    f32 length = __builtin_sqrtf(square(x, z));
    if (length < .01f) {
        if (alarm) next->side = !ride.side;
        return;
    }
    f32 hx = hero->x - centre->x - ride.dx, hz = hero->z - centre->z - ride.dz;
    f32 along = (hx*x + hz*z) / (length*length);
    if (along > 1) along = 1;
    if (along > 0 && square(hx - along*x, hz - along*z) < 6*6) {
        if (!alarm) return;
        f32 side = hx*z < hz*x ? -1 : 1;
        x = -side*hz;
        z = side*hx;
        length = __builtin_sqrtf(square(x, z));
        if (length == 0) return;
    } else if (length <= step) {
        if (alarm) next->side = !ride.side;
        step = length;
    }
    next->dx += step*x/length;
    next->dz += step*z/length;
    f32 radius = __builtin_sqrtf(square(next->dx, next->dz));
    if (radius > 10) {
        next->dx *= 10/radius;
        next->dz *= 10/radius;
    }
    next->heading = func_0041D640(next->dx - ride.dx, next->dz - ride.dz);
    next->running = 1;
}

/* A deferred stop has already advanced the old child for this field. */
static int wait_on_block(struct Stay *stay)
{
    stay->body->model->pos = stay->pos;
    ride.planted = 1;
    return 0;
}

/* Only a live SnapStay renews this request. A destroyed child cannot
 * keep the model attached during a catch or a jump. */
void rider_face(struct Ape *ape)
{
    if (!ride.planted) return;
    ride.planted = 0;
    if (!prepared || !ape->model || ape->gone || ape->gadget) return;
    struct Puppet *model = ape->model;
    model->pos.x += ride.dx;
    model->pos.z += ride.dz;
    if (ride.running || ape->mood == 2) {
        func_00276598(model, ride.heading);
        ((u8 *)model)[0xa1] = 1;
    }
}

/* Only a real stop, hit, dance or capture releases this route. An alarm
 * is a request to seek another platform, including on the second ride. */
AE3_WRAP(s32, func_0057A604, (struct Stay *stay, s32 flags))
{
    struct Ape *ape = stay->body;
    if (!prepared || !ape || !ape->row || ape->row->number != rider[0].number ||
        !ape->model || ape->gone || ape->gadget || !enabled(&tunnel) ||
        !playable() || !same(func_00207F78(), tunnel.area))
        return AE3_NEXT(func_0057A604)(stay, flags);

    ride.planted = 0;
    if (ride.jump && ride.jump != stay->motion)
        ride = (struct Ride){.on = ride.on, .previous = ride.previous, .resume = 1};
    /* A new SnapStay starts with the table's block 6 mark. Rebind only
     * after the native interrupt hands the actor back to the route. */
    if (ride.resume) {
        if (ride.on != HOME) func_003150D0(&stay->anchor, track[ride.on].name);
        ride.resume = 0;
    }
    if (!stay->motion) func_0057A5C0(stay);
    int stop = (flags & 1) || ((flags & 2) && rider_interrupted(ape));
    const u8 *player = func_00221644();
    const struct Vec *hero = player ? (const struct Vec *)(player + 0x30) : NULL;
    int alarm = hero && (ape->mood == 2 || (ape->senses && *ape->senses && func_003167B0(ape->senses) == 1));
    sample();
    if (ride.jump) {
        in_air(stay, hero, stop);
        if (!stop || ride.jump) return 0;
    }
    if (stop) {
        ride = (struct Ride){.on = ride.on, .previous = ride.previous, .resume = 1};
        func_0030FFD0(ape, NULL);
        ((u8 *)ape->model)[0xa1] = 1;
        return 1;
    }

    struct Vec from = stay->pos;
    from.x += ride.dx;
    from.z += ride.dz;
    if (ride.retry > 0) ride.retry -= D_00635488;
    if (ride.rest > 0) ride.rest -= D_00635488;
    else if (alarm && ride.retry <= 0 && D_00635488 > 0) {
        union { struct Vec pos; u128 word; } goal;
        /* Scout the pass at the end of the default wind-up and the
         * longest normal flight. The live task decides at takeoff. */
        f32 flight = 60.f / 69.f - 2 * D_00635488;
        int to = choose(&from, hero, 29.f / 60.f, flight, &goal.pos);
        if (to >= 0) {
            static const _Alignas(16) char jump[32] = "default";
            void *clip = func_00317A3C(jump);
            if (clip) {
                if (stay->motion && !func_003161B8(&stay->motion, 0, 0, 1))
                    return wait_on_block(stay);
                ride.to = to;
                ride.running = 0;
                ape->model->pos = from;
                ride.jump = stay->motion = func_0030C280(ape, goal.word, clip);
                if (!ride.jump) return wait_on_block(stay);
                in_air(stay, hero, 0);
                return 0;
            }
        }
    }

    struct Ride next = ride;
    if (ride.rest <= 0) footwork(&next, ape, &stay->pos, hero, alarm);
    if (next.running != ride.running && stay->motion && !func_003161B8(&stay->motion, 0, 0, 1))
        return wait_on_block(stay);
    if (next.running) {
        static const _Alignas(16) char run[32] = "ape_nrm_run_b";
        if (!stay->motion) stay->motion = func_0030C15C(ape, run, 1, 0);
        if (!stay->motion) return wait_on_block(stay);
        ride = next;
        func_003161B8(&stay->motion, 0, 0, 0);
        return wait_on_block(stay);
    }
    ride = next;
    ride.planted = 1;
    if (alarm) ride.heading = func_0041D640(hero->x - from.x, hero->z - from.z);
    return AE3_NEXT(func_0057A604)(stay, flags);
}

/* NormalProcess (0055BD68) retires the initial route after an alarm.
 * Let the game's idle and escape paths both find the stay again after
 * a hit or dance. IN_PLACE skips walking back to the initial coordinates. */
struct Actions {
    u32 names, strings, edges, links, count, offsets[3];
    struct Action row[3];
    char words[7][32];
};
_Static_assert(__builtin_offsetof(struct Actions, row) == 32 &&
               sizeof(struct Action) == 80, "rider action table");

int rider_ready(void) { return prepared; }
const void *tunnel_actions(const void *raw)
{
    const struct Actions *file = raw;
    static const _Alignas(16) struct Actions actions = {
        .names = 7, .strings = __builtin_offsetof(struct Actions, words),
        .links = sizeof(struct Actions), .count = 3, .offsets = {32, 112, 192},
#define RIDE(key) { .name = "ape_tom_15_" key, .from = {RIDER_X, RIDER_Y, RIDER_Z, 1}, \
                    .to = {0, 0, 1, 1}, .args = 2, .flags = IN_ORDER | IN_PLACE, .verbs = 5, .verb = 2 }
        .row = {RIDE("init"), RIDE("idle"), RIDE("esc")},
#undef RIDE
        .words = {"ngp_ride_end", "block6_tomo_d", "!snap_stay", "ape_nrm_lookl_b",
                  "ape_nrm_std_b", "ape_nrm_lookr_b", "ape_nrm_lookf_b"}
    };
    s32 bytes;
    prepared = enabled(&tunnel) && playable() && same(func_00207F78(), tunnel.area) && file &&
               file_in("/stage/tomo_d", "asq", "actionseq", &bytes) == file && bytes >= 32 &&
               !file->names && file->strings == 32 && !file->edges && file->links == 32 && !file->count;
    ride = (struct Ride){.on = HOME, .previous = -1};
    return prepared ? &actions : raw;
}
