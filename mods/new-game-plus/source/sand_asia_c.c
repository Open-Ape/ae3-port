#include "village.h"
#include "guests_west.h"

/* The village on the Japanese disc has a named spot for 16 inside the
 * sand sculpture. Its nine actions cover only 14, 15 and 17. The hut
 * and swimmer can use the two spare slots, so extend the offset table
 * before adding another action, leaving the disc and its strings alone. */
struct SandActions {
    u32 names, strings, edges, links, count, offsets[39];
    struct Action row[39];
    char words[68][32];
    u16 next[32];
};

_Static_assert(sizeof(struct Action) == 80, "action layout");
_Static_assert(__builtin_offsetof(struct SandActions, row) == 176, "aligned action records");

/* The island's two loungers. The first visit to a seat uses the normal
 * ambush sight check. After the chase they idle on mapped ground instead
 * of trying to find a path back onto the furniture. */
static void chair_actions(struct SandActions *sand, const struct VillageActions *scene)
{
    const char *rest[] = {"!ambush","ape_nrm_std_b","ape_nrm_lookl_b","ape_nrm_std_b","ape_nrm_lookf_b",
                          "!ambush","ape_nrm_lookr_b","ape_nrm_std_b","ape_nrm_lookl_b","ape_nrm_std_b"};
    unsigned first = sand->names;
    for (unsigned i=0; i<COUNT(rest); ++i) name32(sand->words[sand->names++], rest[i]);
    sand->row[sand->count++] = (struct Action){
        .name="ape_asi_30_init", .from={243.44462f,8.21f,-561.83109f}, .to={.347735f,0,.937593f},
        .flags=1|2, .verb=first, .verbs=5
    };
    sand->row[sand->count++] = (struct Action){
        .name="ape_asi_18_init", .from={-190.75688f,20.39f,207.40305f}, .to={.942853f,0,-.333208f},
        .flags=1|2, .verb=first+5, .verbs=5
    };

    /* No nav on this stretch of sand. Run to the foot of the chair,
     * hop sideways over the arm and round the other lounger. Each
     * checkpoint (16) resumes here if a gadget interrupts the run. */
    const struct Action shore[] = {
        {.name="ape_asi_30_esc", .from={250.23f,8.24f,-543.53f}},
        {.name="ngp_sun_hop", .from={219,-2.44f,-542}},
        {.name="ngp_sun_sand", .from={210,-3.62f,-511}},
        {.name="ngp_sun_bend", .from={191,-4.38f,-487}},
        {.name="ngp_sun_path", .from={156,-2.53f,-482}},
        {.name="ngp_sun_bank", .from={125,-.45f,-491}}
    };
    for (unsigned i=0; i<COUNT(shore); ++i) {
        struct Action *step = &sand->row[sand->count++];
        *step = shore[i];
        step->flags = 2|8|16;
        step->verb = i == 1 ? scene->dive.verb : scene->row[8].verb; /* !jump or !force_move and run */
        step->verbs = i == 1 ? 1 : 2;
        if (i+1 < COUNT(shore)) {
            step->links = 1;
            step->link = sand->edges;
            sand->next[sand->edges++] = sand->count;
        }
    }
    /* From triangle 181 the ordinary chase can reach the phone. */
    sand->row[sand->count++] = (struct Action){
        .name="ape_asi_30_idle", .from={82,2.23f,-477}, .to={.89f,0,-.46f},
        .flags=1, .verb=first+6, .verbs=4
    };
    /* On the pier the game itself has a jump link from 192 to 228. */
    sand->row[sand->count] = (struct Action){
        .name="ape_asi_18_esc", .from={-179.44f,20.41f,201.06f},
        .flags=8, .link=sand->edges, .links=1
    };
    sand->next[sand->edges++] = ++sand->count;
    sand->row[sand->count++] = (struct Action){
        .name="ngp_pier_step", .from={-185.28f,11.58f,186.38f}, .flags=8|16
    };
    sand->row[sand->count++] = (struct Action){
        .name="ape_asi_18_idle", .from={-185.28f,11.58f,186.38f}, .to={-.258f,0,.966f},
        .flags=1, .verb=first+1, .verbs=4
    };
}

const void *sand_actions(const struct VillageActions *scene)
{
    static _Alignas(16) struct SandActions sand;
    sand.names = 20;
    sand.strings = __builtin_offsetof(struct SandActions, words);
    sand.edges = scene->edges;
    sand.links = __builtin_offsetof(struct SandActions, next);
    sand.count = scene->count;
    copy_bytes(sand.row, scene->row, sizeof scene->row);
    sand.row[9] = scene->dive;
    if (scene->count == 11) sand.row[10] = scene->lift;
    copy_bytes(sand.words, scene->words, sizeof scene->words);
    copy_bytes(sand.next, scene->next, sizeof scene->next);

    /* The cut room has its own supine rest, shake and yawn. Leave
     * sight and the warning to the next beach's ambush process. */
    const char *opening[] = {
        "!ambush", "ape_sna_kutu_b", "ape_sna_jtbt1_b",
        "ape_sna_kutu_b", "ape_sna_jtbt2_b"
    };
    sand.row[sand.count++] = (struct Action){
        .name = "ape_asi_16_init", .from = {SAND_X, SAND_HEIGHT, SAND_Z},
        .to = {0,0,1}, .flags = 1|2, .verbs = COUNT(opening), .verb = sand.names
    };
    for (unsigned i=0; i<COUNT(opening); ++i) name32(sand.words[sand.names++], opening[i]);

    /* Round the back of the mound and across the upper beach. No link
     * at the far end, so AlarmedProcess hands back to free flight. */
    sand.row[sand.count] = (struct Action){
        .name = "ape_asi_16_esc", .from = {-332,-2,-393}, .flags = 8,
        .links = 1, .link = sand.edges
    };
    sand.next[sand.edges++] = ++sand.count;
    sand.row[sand.count++] = (struct Action){
        .name = "ngp_sand_high", .from = {-282,-1,-443}, .flags = 8
    };

    /* Once the chase is over he comes back to inspect the empty hollow.
     * Leave approach and turn on, even if he lost us on the far shore. */
    const char *inspect[] = {"!ambush","ape_nrm_lookf_b","ape_nrm_std_b","ape_nrm_kayui_b","ape_nrm_lookl_b"};
    sand.row[sand.count++] = (struct Action){
        .name = "ape_asi_16_idle", .from = {-305,.34f,-362.7f},
        .to = {-.89f,0,.457f}, .flags = 1, .verbs = COUNT(inspect), .verb = sand.names
    };
    for (unsigned i=0; i<COUNT(inspect); ++i) name32(sand.words[sand.names++], inspect[i]);
    /* The cave sentry watches the path. The swimmer checks both the
     * pier and the shallows before the run and dive. */
    const char *watch[] = {"!ambush", "ape_nrm_lookl_b", "ape_nrm_std_b", "ape_nrm_kayui_b", "ape_nrm_lookr_b"};
    sand.row[3].flags |= 1;
    sand.row[3].verb = sand.names;
    sand.row[3].verbs = COUNT(watch);
    for (unsigned i=0; i<COUNT(watch); ++i) name32(sand.words[sand.names++], watch[i]);
    /* The second actor has no escape on the disc. Reuse the first
     * actor's cave route, including the stage trigger for the next call. */
    sand.row[sand.count] = scene->row[4];
    name32(sand.row[sand.count++].name,"ape_asi_17_a_esc");
    const char *water[] = {"ape_nrm_lookf_b", "ape_nrm_hasyagi1_b", "ape_nrm_hasyagi1_b",
                           "ape_nrm_safe_b", "ape_nrm_lookr_b", "ape_nrm_lookl_b"};
    sand.row[0].flags |= 1;
    sand.row[0].verb = sand.names;
    sand.row[0].verbs = COUNT(water);
    for (unsigned i=0; i<COUNT(water); ++i) name32(sand.words[sand.names++], water[i]);
    /* This side of the water has no monkey paths. Swim a hook through
     * the shallows and jump back onto the beach's own triangle 160.
     * Hand back to free flight there, never in uncharted water. */
    int stroke = sand.names;
    name32(sand.words[sand.names++],"!force_move");
    name32(sand.words[sand.names++],"ape_nrm_swim_b");
    sand.row[9].link = sand.edges;
    sand.row[9].links = 1;
    sand.next[sand.edges++] = sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ngp_swim_out", .from={-67,-6.5f,-108,1}, .flags=2|8,
        .verb=stroke, .verbs=2, .link=sand.edges, .links=1
    };
    sand.next[sand.edges++] = sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ngp_swim_back", .from={-168,-6.5f,-243,1}, .flags=2|8,
        .verb=stroke, .verbs=2, .link=sand.edges, .links=1
    };
    sand.next[sand.edges++] = sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ngp_swim_beach", .from={-168,-2,-408,1}, .flags=2|8,
        .verb=scene->dive.verb, .verbs=1
    };
    if (scene->count == 11) {
        const char *hang[] = {"!wait_trigger", "ape_nrm_untei_wat1_b", "ape_nrm_untei_wat2_b"};
        sand.row[2].verb = sand.names;
        sand.row[2].verbs = COUNT(hang);
        for (unsigned i=0; i<COUNT(hang); ++i) name32(sand.words[sand.names++], hang[i]);
    }
    const char *dig[] = {"ape_yki_kaki1_b","ape_yki_kaki2_b","ape_yki_kaki1_b"};
    unsigned digging = sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ape_asi_19_init", .from={-335.6f,.28f,-336}, .to={-.996195f,0,.087156f},
        .flags=1|2, .verbs=COUNT(dig), .verb=sand.names
    };
    for (unsigned i=0; i<COUNT(dig); ++i) name32(sand.words[sand.names++],dig[i]);
    sand.row[sand.count] = sand.row[sand.count-1];
    name32(sand.row[sand.count].name,"ape_asi_19_idle");
    sand.row[sand.count++].flags=1;
    /* Step in, pack the sand, check the result, and go back for more.
     * Start at the scoop but walk back to it after losing the player. */
    for (unsigned i=digging; i<sand.count; ++i) {
        sand.row[i].links=1;
        sand.row[i].link=sand.edges;
    }
    sand.next[sand.edges++]=sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ngp_dig_pat", .from={-342.6f,.22f,-336.1f}, .to={-1,0,0},
        .flags=1, .verbs=2, .verb=sand.names, .link=sand.edges, .links=1
    };
    name32(sand.words[sand.names++],"ape_yki_dan2_b");
    name32(sand.words[sand.names++],"ape_nrm_lookf_b");
    sand.next[sand.edges++]=digging+1;
    sand.row[sand.count] = (struct Action){
        .name="ape_asi_19_esc", .from={-322,.6f,-375,1}, .flags=2|8,
        .verb=scene->dive.verb, .verbs=1, .links=1, .link=sand.edges
    };
    sand.next[sand.edges++] = ++sand.count;
    sand.row[sand.count++] = (struct Action){
        .name="ngp_dig_run", .from={-286,1,-397}, .flags=8
    };
    chair_actions(&sand,scene);
    /* Only the live actions have offsets. The hut can leave one out. */
    for (unsigned i=0; i<sand.count; ++i)
        sand.offsets[i] = __builtin_offsetof(struct SandActions, row) + i * sizeof(struct Action);
    return &sand;
}

extern f32 func_00310D28(void); /* monkeyDance_getGenieTime */

/* The island stage stays switched on after its first use. The stock
 * generator would bring the crab straight back after every retreat.
 * Wait for the next real dance here before releasing this generator. */
AE3_WRAP(void, func_005DCB84, (u8 *generator)) /* GeneratorEntity_generate */
{
    if (same((const char *)generator + 0xa0, "sw_majinstg_00") &&
        same((const char *)generator + 0x120, "ape_asi_17_a") && in_play(&palace)) {
        const u8 *hero = func_00221644();
        if (!hero || func_00310D28() < 0) return;
        const struct Vec *pos = (const struct Vec *)(hero + 0x30);
        f32 x = pos->x + 495, z = pos->z + 471;
        if (pos->y < 100 || x*x + z*z > 32*32) return;
    }
    AE3_NEXT(func_005DCB84)(generator);
}

/* The swimmer also borrows the hut profile, which sees 300 units down the beach. */
void beach_sight(struct Profile *profile, f32 range)
{
    profile->alert_delay = .3f;
    profile->alert_dist = range;
    profile->alert_look = .3f;
    profile->near = 15;
    for (unsigned i = 0; i < COUNT(profile->sight); ++i) profile->sight[i] = range;
    profile->interval = .5f;
    profile->walk = profile->run;
}

/* Sandy's own profile copy lasts for the area. A new visit starts
 * covered again, but he cannot bury himself halfway through a chase. */
static struct Profile *covered;
/* Regaining sight in the bay restarts the escape, including its
 * land sprint. Rejoin the native route at a swimming step instead.
 * Keep its own cursor so the game clears it on completing the route. */
AE3_WRAP(void *, func_0030D250, (void *owner, const struct Cue **escape, s32 skip_notice))
{
    struct Ape *body = owner;
    if (body && body->row && body->row->number == 365 && body->model &&
        body->model->pos.y < -4 && enabled(&palace) && playable() &&
        same(func_00207F78(), palace.area) && escape && *escape &&
        same((*escape)->name,"ape_asi_15_esc")) {
        const struct Cue *cue = *escape;
        const struct Vec *at = &body->model->pos;
        int leg = at->x < -147 ? 4 : at->x < -78 || at->z > -131 ? 3 : 2;
        for (int i=0; i<leg && cue; ++i) cue = cue->links == 1 ? cue->next[0] : NULL;
        if (cue) *escape = cue;
    }
    return AE3_NEXT(func_0030D250)(owner,escape,skip_notice);
}

static int posed;
static int rising, dust;
static f32 last_scoop;
static int gripping, netted;
static int warning, warning_age;
void sand_ready(struct Profile *profile)
{
    /* A shorter version of ape_asi_09's sight bands. From across
     * the bay his helmet is too small to see before the burst. */
    static const f32 sight[] = {12,24,32,42,58,64,70,74,78,80};
    copy_bytes(profile->sight,sight,sizeof sight);
    profile->angle = 130;
    profile->near = 25;
    profile->alert_dist = 62;
    profile->alert_delay = .3f;
    profile->alert_look = .3f;
    profile->interval = .5f;
    covered = profile;
    posed = 0;
    rising = dust = 0;
    warning = warning_age = 0;
    last_scoop = 0;
    gripping = netted = 0;
}

/* The island mesh and its collision are one piece. Fit the pose to its
 * hollow instead of moving either one. Only the local pose in the live
 * Puppet changes, the motion data and the other monkeys share nothing. */
struct Joint { struct Vec x,y,z,pos; };
extern const char *func_00275D5C(struct Puppet *, s32); /* Puppet_getMotionName */
extern void *func_00276148(struct Puppet *); /* Puppet_getAnimator */
extern f32 func_0023CAC8(void *, s32);       /* Animator_getTime */
extern void func_0023CF88(void *);           /* Animator_onPostureChanged */
extern s32 func_00276380(struct Puppet *, const char *, s32); /* Puppet_findNode */
extern struct Joint *func_002764AC(struct Puppet *); /* Puppet_getLocalMatrices */
extern void func_002764C8(struct Puppet *); /* Puppet_onLocalMatricesChanged */
extern struct Joint *func_002764E4(struct Puppet *); /* Puppet_getNodeMatrices */
extern void func_00276154(struct Puppet *, const struct Vec *, s32); /* Puppet_setOffset */
extern void *func_0016563C(void *, const char *, const struct Joint *); /* effects_playWithMatrix */

enum { ROOT, HEAD, EYE_L, EYE_R, LEFT, RIGHT, ELBOW_L, ELBOW_R, HAND_L, HAND_R, JOINTS };
static s32 joint[JOINTS];

static int find_joints(struct Puppet *puppet)
{
    static const _Alignas(16) char names[JOINTS][32] = {
        "jnt_root", "jnt_head", "jnt_eyeL", "jnt_eyeR",
        "jnt_armL1", "jnt_armR1", "jnt_armL2", "jnt_armR2", "jnt_handL", "jnt_handR"
    };
    for (unsigned i=0; i<JOINTS; ++i) {
        joint[i] = func_00276380(puppet,names[i],0);
        if (joint[i] < 0) return 0;
    }
    return 1;
}

/* A short ease into and out of a nod or a blink. */
static f32 close_lids(f32 t)
{
    if (t <= 0 || t >= 1) return 0;
    f32 v = 4*t*(1-t);
    return v*v;
}

static void rest_in_sand(struct Puppet *puppet, int dozing, f32 lift, f32 cover)
{
    struct Joint *local = func_002764AC(puppet);
    /* The stock roll spreads his arms out to take his weight. They
     * fit along his sides until his shoulders break the surface. */
    if (cover > .03f) {
        for (int i=LEFT; i<=HAND_R; ++i) {
            struct Joint *arm = &local[joint[i]];
            /* Fold the forearms in, clear of both narrow sides of the waist. */
            f32 x = i > RIGHT ? 1 : -.28f, y = i == LEFT ? -.96f : i == RIGHT ? .96f : 0;
            arm->x = (struct Vec){ x,y,0,0};
            arm->y = (struct Vec){-y,x,0,0};
            arm->z = (struct Vec){ 0,0,1,0};
        }
    }
    if (dozing) {
        f32 t = func_0023CAC8(func_00276148(puppet),0);
        /* Glance toward the shovel between blinks. */
        f32 turn = close_lids((t-1.45f)/1.75f) * .32f;
        struct Joint *neck = &local[joint[HEAD]];
        f32 cos = (1-turn*turn)/(1+turn*turn), sin = 2*turn/(1+turn*turn);
        struct Vec x = neck->x, z = neck->z;
        neck->x = (struct Vec){cos*x.x-sin*z.x,cos*x.y-sin*z.y,cos*x.z-sin*z.z,0};
        neck->z = (struct Vec){sin*x.x+cos*z.x,sin*x.y+cos*z.y,sin*x.z+cos*z.z,0};
        f32 shut = close_lids((t-.32f)/1.35f);
        for (int i=EYE_L; i<=EYE_R; ++i) {
            struct Vec *up = &local[joint[i]].y;
            f32 open = 1-.98f*shut;
            up->x *= open;
            up->y *= open;
            up->z *= open;
        }
    }
    func_002764C8(puppet);

    /* Chin at the shoulder end of the sculpture, feet toward the hips (+Z).
     * Keep the full-size puppet at its normal near scale even when the
     * camera pulls back. Move the buried pose, never the catch target. */
    f32 scale = *(const f32 *)((u8 *)puppet + 0x84);
    if (!(scale > 0)) return;
    *(f32 *)((u8 *)puppet + 0x9c) = 1;
    const struct Vec head = func_002764E4(puppet)[joint[HEAD]].pos;
    _Alignas(16) struct Vec offset = {
        -head.x*cover, ((.37f + lift - puppet->pos.y)/scale - head.y)*cover, ((SAND_NECK-SAND_Z)/scale - head.z)*cover, 1
    };
    func_00276154(puppet,&offset,0);
    posed = 1;
}

static int in_mound(const struct Ape *body)
{
    return covered && body && body->row == covered && !covered->number && same(func_00207F78(), palace.area);
}

/* A scoop can repeat while the player is at the far end of the bay.
 * Limit the ordinary one-shot to the nearby beach. */
static int nearby(const struct Vec *point)
{
    const u8 *hero = func_00221644();
    if (!hero) return 0;
    const struct Vec *at = (const struct Vec *)(hero + 0x30);
    f32 x = at->x - point->x, y = at->y - point->y, z = at->z - point->z;
    return x*x + y*y + z*z < 145*145;
}

static void sand_cloud(void)
{
    _Alignas(16) char cue[32];
    static const _Alignas(16) struct Joint rim = {
        {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {SAND_X,3.1f,SAND_NECK+2,1}
    };
    _Alignas(16) s32 effect[4];
    name32(cue,"fx_com_SandLarge");
    func_0016563C(effect,cue,&rim);
    if (nearby(&rim.pos)) {
        name32(cue,"COM2_Saru_Jump_Sand");
        func_00362178(cue);
    }
}

static int sculptor(const struct Ape *body)
{
    return body && body->row && body->row->number == 563 && in_play(&palace);
}

/* The hand attachment dies with the puppet. An idle RangeSwitch owns the
 * planted tool for the whole visit, even when Scoops was already caught.
 * Switch both in the same picture, including a draw before the first update.
 * As in EnemySpawn_AnimTimer_update, +880 stops RangeSwitch_preDraw from
 * overwriting the model's shown byte. Never keep either object across loads. */
static void show_spade(struct Ape *body)
{
    static const _Alignas(16) char spot[32] = "ngp_spade";
    u8 *stand = func_0020B150(spot);
    u8 *model = stand ? *(u8 **)(stand + 0x64c) : NULL;
    int held = gripping && !netted && !body->gone && !body->gadget && body->mood < 2;
    if (!func_002767B8(body->model,body->row->parts[8],held)) held = 0;
    if (model) {
        stand[0x880] = 1;
        model[0x30] = !held;
    }
}

/* HeldProcess continues the last motion in slow motion. A net can take
 * Scoops mid-swing, between his update and the next picture. */
static void catch_sculptor(struct Ape *body)
{
    if (!sculptor(body)) return;
    if (!warning && covered) warning = 1;
    netted = 1;
    gripping = 0;
    last_scoop = 0;
    show_spade(body);
}

/* Kaki1 and kaki2 both release at tick 32. The shared ANX event is
 * a snowball throw in Snow Festival. Kick sand over the waist instead. */
static void scoop(struct Ape *body)
{
    struct Puppet *puppet = body->model;
    const char *clip = func_00275D5C(puppet,0);
    int working = !netted && !body->gone && !body->gadget && body->mood < 2 && clip;
    int digging = working && (same(clip,"ape_yki_kaki1_b") || same(clip,"ape_yki_kaki2_b"));
    int pats = working && same(clip,"ape_yki_dan2_b");
    /* Wait for the hand to finish blending out of the walk. Keep hold
     * between swings. A turn on the way home can be anywhere on the beach. */
    gripping = digging && (gripping || *(const f32 *)((u8 *)puppet + 0x10c) <= 0);
    if (!digging && !pats) {
        last_scoop = 0;
        return;
    }
    f32 t = func_0023CAC8(func_00276148(puppet),0);
    f32 contact = (pats ? 28.f : 32.f)/60;
    if (last_scoop < contact && t >= contact) {
        static const _Alignas(16) char sand[32] = "fx_com_SandSmall", sound[32] = "COM2_NonDamage_Sand";
        static const _Alignas(16) struct Joint waist = {
            {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {SAND_X,3.1f,-334,1}
        };
        _Alignas(16) s32 effect[4];
        if (!pats) func_0016563C(effect,sand,&waist);
        if (nearby(&waist.pos)) {
            _Alignas(16) char cue[32];
            name32(cue,pats ? "COM2_Saru_FootStep_Sand" : sound);
            func_00362178(cue);
        }
    }
    last_scoop = t;
}

static void burst(struct Ape *body)
{
    if (!in_mound(body)) return;
    covered = NULL;
    if (!posed) return;
    if (!warning) warning = 563;
    static const _Alignas(16) struct Vec clear = {0,0,0,1};
    func_00276154(body->model,&clear,0);
    func_0023CF88(func_00276148(body->model));
    if (!dust) sand_cloud();
}

struct Notice { void *table; struct Ape *body; f32 time, duration; };
extern s32 func_00276B68(struct Puppet *, const char *, u8, u32, f32); /* Puppet_setMotion */
extern void func_002767F4(struct Puppet *); /* Puppet_applyMotions */

extern s32 func_00276370(struct Puppet *); /* Puppet_getNodeCount */
extern f32 func_002773D4(struct Puppet *, s32, s32); /* Puppet_getMotionLength */
extern void func_00277118(struct Puppet *, u32, f32); /* Puppet_setRate */
extern s32 func_0023CAA4(void *, s32); /* Animator_getMotionId */
extern void func_0023C1D8(void *, s32); /* Animator_setMotion */
extern void func_0023C898(void *, f32); /* Animator_setFirstTime */
extern f32 func_0036DA14(f32); /* fastSin */
extern f32 func_0036DBF4(f32); /* fastCos */

static const _Alignas(16) char recline[32] = "ape_nrm_dmglb2_b";
static s32 recline_id;

struct Chair {
    struct Profile *profile;
    struct Puppet *puppet;
    s32 root, spine, head, eye[2], nodes;
    int getting_up;
    f32 reply;
};
enum { BEACH, PIER };
static struct Chair chairs[2];
static _Alignas(16) struct Joint reclining[2][128];

int chairs_ready(void)
{
    /* Sight bands of the island's ordinary yellow shorts. Only the
     * route on the uncharted sand uses walk speed for a forced run. */
    /* Sunny is asleep. Shady watches the walkway, with less chance of
     * spotting the player below the boards on the far side of the pier. */
    chairs[BEACH] = (struct Chair){.profile=profile_of("ape_asi_30")};
    chairs[PIER] = (struct Chair){.profile=profile_of("ape_asi_18")};
    recline_id = func_0025F14C(func_0025F0CC(),recline);
    if (recline_id < 0) return 0;
    for (unsigned i=0; i<COUNT(chairs); ++i) {
        struct Profile *p = chairs[i].profile;
        if (!p || p->number != 564+(int)i) return 0;
        name32(p->parts[3],"ape_nrmy_pants_b");
        beach_sight(p,i == PIER ? 86 : 43);
        p->offset = 0;
        p->angle = i == PIER ? 124 : 82;
        if (i == PIER) p->walk = 20;
        else {
            /* The armrest stops a runner outside the old hearing radius. */
            p->near = 35;
            p->alert_delay = .15f;
        }
    }
    return 1;
}

static struct Chair *on_chair(const struct Ape *body)
{
    if (!body || !body->row || !body->model) return NULL;
    int n = body->row->number;
    if (n != 564 && n != 565) return NULL;
    struct Chair *seat = &chairs[n-564];
    if (body->row != seat->profile || (seat->puppet && seat->puppet != body->model)) return NULL;
    return in_play(&palace) ? seat : NULL;
}

/* Use the ordinary puppet for the looks and the sight cone. Sample
 * the supine frame once on this rig, without playing a knockdown or
 * dispatching its impact events. The animator owns no new motions. */
static int take_seat(struct Chair *seat, struct Puppet *p)
{
    static const _Alignas(16) char names[][32] = {
        "jnt_root", "jnt_spin1", "jnt_head", "jnt_eyeL", "jnt_eyeR"
    };
    s32 *indices[] = {&seat->root, &seat->spine, &seat->head, &seat->eye[0], &seat->eye[1]};
    func_002764AC(p); /* The first query initializes the node set even off camera. */
    s32 nodes = func_00276370(p);
    if (nodes <= 0 || (unsigned)nodes > COUNT(reclining[0])) return 0;
    for (unsigned i=0; i<COUNT(names); ++i) {
        *indices[i] = func_00276380(p,names[i],0);
        if (*indices[i] < 0 || *indices[i] >= nodes) return 0;
    }
    void *animator = func_00276148(p);
    func_0023C1D8(animator,recline_id);
    func_0023C898(animator,.5f);
    __builtin_memcpy(reclining[seat-chairs],func_002764AC(p),nodes*sizeof(struct Joint));
    func_002767F4(p);
    seat->nodes = nodes;
    seat->puppet = p;
    return 1;
}

static void leave_seat(struct Chair *seat)
{
    static const _Alignas(16) struct Vec clear = {0,0,0,1};
    seat->profile = NULL;
    if (!seat->puppet) return;
    func_00276154(seat->puppet,&clear,0);
    func_0023CF88(func_00276148(seat->puppet));
    seat->puppet = NULL;
}

/* The cry carries across the water. The other guest opens his eyes
 * and glances over. Only his own senses can start his chase. */
static void call_across(const struct Chair *seat)
{
    struct Chair *other = &chairs[seat == &chairs[BEACH] ? PIER : BEACH];
    if (other->profile && !other->getting_up) other->reply = 1.5f;
}

static void chair_catch(struct Ape *body)
{
    struct Chair *seat = on_chair(body);
    if (!seat) return;
    if (!seat->getting_up) call_across(seat);
    leave_seat(seat);
}

/* Rotate each row about a unit axis in its parent's space. For the
 * spine the axis is actor X expressed in root coordinates. Keep the
 * joint pivot, except when pitching the entire model about its origin. */
static void rotate_joint(struct Joint *bone, struct Vec axis, f32 degrees, int move_origin)
{
    f32 radians = degrees * .01745329252f;
    f32 c = func_0036DBF4(radians), s = func_0036DA14(radians);
    struct Vec *rows[] = {&bone->x,&bone->y,&bone->z,&bone->pos};
    for (int i=0; i<3+move_origin; ++i) {
        struct Vec v = *rows[i];
        f32 d = (1-c)*(v.x*axis.x + v.y*axis.y + v.z*axis.z);
        rows[i]->x = c*v.x + d*axis.x + s*(axis.y*v.z-axis.z*v.y);
        rows[i]->y = c*v.y + d*axis.y + s*(axis.z*v.x-axis.x*v.z);
        rows[i]->z = c*v.z + d*axis.z + s*(axis.x*v.y-axis.y*v.x);
    }
}

static f32 fraction(f32 v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static f32 seat_height(int pier, f32 tick)
{
    /* Helmet, hands, shorts and heels measured against each slat. */
    static const f32 keys[][3] = {
        {30,8.43f,20.57f}, {32,8.51f,20.62f}, {34,8.55f,20.65f},
        {36,8.79f,20.93f}, {40,8.73f,20.93f}, {42,8.73f,20.93f},
        {46,8.84f,21.02f}, {52,8.81f,21.02f}, {56,8.70f,20.90f},
        {60,8.30f,20.50f}, {64,8.21f,20.41f}
    };
    for (unsigned i=1; i<COUNT(keys); ++i) {
        const f32 *a = keys[i-1], *b = keys[i];
        if (tick <= b[0]) {
            f32 t = fraction((tick-a[0])/(b[0]-a[0]));
            return a[1+pier] + t*(b[1+pier]-a[1+pier]);
        }
    }
    return keys[COUNT(keys)-1][1+pier];
}

static int chair_before(struct Chair *seat, struct Ape *body)
{
    struct Puppet *p = body->model;
    const char *clip = func_00275D5C(p,0);
    int resting = body->mood < 2 && clip &&
        (same(clip,"ape_nrm_std_b") || same(clip,"ape_nrm_lookf_b") ||
         same(clip,"ape_nrm_lookl_b") || same(clip,"ape_nrm_lookr_b") ||
         same(clip,"ape_nrm_looklb_b") || same(clip,"ape_nrm_lookrb_b"));
    int expected = seat->getting_up ? clip && same(clip,recline) : resting;
    if (body->gone || body->gadget || !expected) {
        leave_seat(seat);
        return 0;
    }
    if (!seat->puppet && !take_seat(seat,p)) {
        ae3_log("Cannot fit the lounger for %s.",body->row->name);
        leave_seat(seat);
        return 0;
    }
    /* A shortened update can reuse the preceding matrices. Remove the
     * fitted pose before the next look and the native sight test. */
    func_0023CF88(func_00276148(p));
    func_00276598(p,seat == &chairs[PIER] ? 1.91050023f : .35515356f);
    return 1;
}

static void fit_chair(struct Chair *seat)
{
    struct Puppet *p = seat->puppet;
    int pier = seat == &chairs[PIER];
    void *animator = func_00276148(p);
    if (seat->getting_up) {
        /* Puppet_update can advance the motion without refreshing the
         * animator on a distant field. Fit the same tick on both, and
         * discard any queued look turns before touching the spine. */
        if (func_0023CAA4(animator,0) != recline_id)
            func_0023C1D8(animator,recline_id);
        func_0023C898(animator,*(const f32 *)((u8 *)p + 0x100));
        func_0023CF88(animator);
    }
    f32 time = func_0023CAC8(animator,0);
    f32 tick = seat->getting_up ? time*60 : 30;
    f32 breath = 0;
    struct Joint *local = func_002764AC(p);
    if (!seat->getting_up) {
        /* Follow the game's look with the face alone. Close the eyes
         * between looks, unless the other guest has just cried out. */
        f32 glance = local[seat->head].z.x;
        f32 length = func_002773D4(p,0,0);
        f32 phase = length > 0 ? time/length : 0;
        f32 shift = close_lids(phase);
        f32 answer = close_lids(seat->reply/1.5f);
        if (seat->reply > 0) seat->reply -= D_00635488;
        int nap = same(func_00275D5C(p,0),"ape_nrm_std_b");
        f32 shut = !pier ? 1-answer : nap ? fraction(shift*2) : close_lids((time-.18f)/.16f);
        shut *= 1-fraction(4*answer);
        __builtin_memcpy(local,reclining[pier],seat->nodes*sizeof *local);
        for (unsigned i=0; i<COUNT(seat->eye); ++i) {
            struct Vec *up = &local[seat->eye[i]].y;
            f32 open = 1-.97f*shut;
            up->x *= open;
            up->y *= open;
            up->z *= open;
        }
        breath = .8f*(shift + answer*(1-shift));
        f32 turn = (pier ? 3 : -3)*answer + (1-answer)*shift*glance*3;
        rotate_joint(&local[seat->head],(struct Vec){0,1,0,0},turn,0);
    }
    struct Joint *root = &local[seat->root];
    struct Vec right = {root->x.x,root->y.x,root->z.x,0};
    f32 bend = (pier ? 65.3f : 23.65f)*fraction((44-tick)/8) + breath;
    if (bend > 0) rotate_joint(&local[seat->spine],right,bend,0);
    if (pier && tick < 40)
        rotate_joint(root,(struct Vec){1,0,0,0},-1.75f*fraction((40-tick)/4),1);
    func_002764C8(p);
    f32 scale = *(const f32 *)((u8 *)p + 0x84);
    if (scale > 0) {
        _Alignas(16) struct Vec up = {0,(seat_height(pier,tick)-p->pos.y)/scale,0,1};
        func_00276154(p,&up,0);
    }
}

/* The alarm clip finishes on his back. Let the ordinary alarm supply
 * the cry and the signal, then use the get-up half of the knockdown
 * motion, after its impact events, before turning him over to flight. */
AE3_WRAP(s32, func_00560B40, (struct Notice *notice, s32 flags)) /* monkey_NoticeProcess_update */
{
    struct Ape *body = notice->body;
    struct Chair *seat = on_chair(body);
    if (seat && seat->puppet && !(flags & 3)) {
        int start = notice->time < 0;
        s32 result = AE3_NEXT(func_00560B40)(notice,flags);
        if (result || body->gadget || body->gone) {
            leave_seat(seat);
        } else if (start) {
            /* Notice has supplied the sound, ! and alarm. Replace its
             * upright startle before the next Puppet_update. The guest
             * already propped up on the pier is quicker to his feet. */
            struct Puppet *p = seat->puppet;
            call_across(seat);
            if (func_00276B68(p,recline,1,0,.5f)) {
                f32 rate = seat == &chairs[PIER] ? 1.1f : 1;
                *(f32 *)((u8 *)p + 0x10c) = 0;
                /* Puppet combines the requested speed with the motion's
                 * attribute. Keep the notice clock on the same 34 ticks. */
                f32 attribute = *(const f32 *)((u8 *)p + 0xf4);
                func_00277118(p,0,attribute > 0 ? rate/attribute : rate);
                func_002767F4(p);
                notice->duration = (34.f/60)/rate;
                seat->getting_up = 1;
            } else {
                leave_seat(seat);
            }
        }
        return result;
    }
    if (!warning && covered && !(flags & 3) && sculptor(body)) warning = 1;
    if (!in_mound(body) || !posed || (flags & 3))
        return AE3_NEXT(func_00560B40)(notice, flags);
    struct Puppet *puppet = body->model;
    static const _Alignas(16) char alarm[32] = "ape_sna_fnd_b";
    static const _Alignas(16) char recover[32] = "ape_nrm_dmglb2_b";
    int start = notice->time < 0;
    s32 result = AE3_NEXT(func_00560B40)(notice, flags);
    if (start && !result) {
        func_00276598(puppet,0);
        if (func_00276B68(puppet,alarm,1,0,0)) {
            /* Discard the standing alarm which the disc just queued. */
            *(f32 *)((u8 *)puppet + 0x10c) = 0;
            func_002767F4(puppet);
            notice->duration = .7f;
        }
    } else if (!dust && !result && notice->time >= .21f) {
        /* The sand takes nine fields to reach the surface. */
        sand_cloud();
        dust = 1;
    } else if (!rising && !result && notice->time >= .36f) {
        rising = 1;
        func_00276B68(puppet,recover,1,0,44.0f/60);
        func_002767F4(puppet);
    }
    return result;
}

/* The normal update samples the lamp and attaches the glow to it.
 * Finish posing after the regular sight check and before the lamp. */
static struct Ape *settling;
static void settle(struct Ape *body, struct Puppet *puppet)
{
    struct Chair *seat = on_chair(body);
    if (seat && seat->puppet) {
        fit_chair(seat);
        return;
    }
    if (!in_mound(body)) return;
    const char *name = func_00275D5C(puppet,0);
    if (!posed && (!name || !name[0])) return;
    int rest = same(name,"ape_sna_kutu_b");
    if (!body->gadget && (rest || same(name,"ape_sna_jtbt1_b") ||
        same(name,"ape_sna_jtbt2_b") || same(name,"ape_sna_fnd_b"))) {
        f32 t = func_0023CAC8(func_00276148(puppet),0);
        f32 lift = same(name,"ape_sna_fnd_b") ? (t < .25f ? t*1.4f : .35f) : 0;
        rest_in_sand(puppet,rest,lift,1);
    } else if (rising && !body->gadget && same(name,"ape_nrm_dmglb2_b")) {
        f32 t = (func_0023CAC8(func_00276148(puppet),0) - 44.0f/60)*3;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        rest_in_sand(puppet,0,.35f,1-t*t*(3-2*t));
    } else {
        burst(body);
    }
}

AE3_WRAP(s32, func_0030F380, (u8 fired, s32 *gadget, f32 shown)) /* monkeyEvent_chooseKind */
{
    if (settling) {
        struct Ape *body = settling;
        settling = NULL;
        settle(body,body->model);
    }
    return AE3_NEXT(func_0030F380)(fired,gadget,shown);
}

/* Puppet_preDraw copies the scale into the model. The rest of
 * monkeyBody_preDraw computes next frame's distance scale as usual. */
AE3_WRAP(void, func_00310664, (struct Ape *body)) /* monkeyBody_preDraw */
{
    struct Chair *seat = on_chair(body);
    if (sculptor(body)) show_spade(body);
    if (seat) {
        /* The area can draw its first picture before the first body update. */
        if (!seat->puppet && chair_before(seat,body)) fit_chair(seat);
        if (seat->puppet) *(f32 *)((u8 *)seat->puppet + 0x9c) = 1;
    }
    AE3_NEXT(func_00310664)(body);
    if (posed && in_mound(body)) *(f32 *)((u8 *)body->model + 0x9c) = 1;
}

void sand_before(struct Ape *body)
{
    struct Chair *seat = on_chair(body);
    if (seat) {
        if (chair_before(seat,body)) settling = body;
        return;
    }
    /* Give the partner time to hear the other one's cry. The sensors
     * and AlarmedProcess still own the actual turn, warning and run. */
    if (warning && warning_age < 19 && ((warning == 1 && in_mound(body)) || (warning == 563 && sculptor(body)))) {
        if (++warning_age == 19 && !body->gadget && body->mood < 2 && body->senses && *body->senses) {
            const u8 *hero = func_00221644();
            if (hero) {
                func_003167E0(body->senses,1);
                (*body->senses)->target = *(const struct Vec *)(hero + 0x30);
            }
        }
    }
    if (!in_mound(body)) return;
    struct Puppet *puppet = body->model;
    if (!posed) {
        if (!find_joints(puppet)) covered = NULL;
    } else {
        func_0023CF88(func_00276148(puppet));
    }
    /* The noise response normally stands up to listen. Use the
     * village's own questioning head shake until the real alarm. */
    if (covered && !body->gadget && !rising) {
        const char *want = func_00275D5C(puppet,0);
        if (body->mood < 2 && (same(want,"ape_nrm_std_b") || same(want,"ape_nrm_lookl_b") ||
            same(want,"ape_nrm_lookr_b") || same(want,"ape_nrm_lookf_b") ||
            same(want,"ape_nrm_looklb_b") || same(want,"ape_nrm_lookrb_b"))) {
            static const _Alignas(16) char look[32] = "ape_sna_jtbt1_b";
            func_00276B68(puppet,look,1,0,0);
            *(f32 *)((u8 *)puppet + 0x10c) = 0;
            func_002767F4(puppet);
        }
        func_00276598(puppet,0);
    }
    settling = body;
}

void sand_after(struct Ape *body)
{
    if (sculptor(body)) scoop(body);
    if (settling == body) {
        settling = NULL;
        settle(body,body->model);
    }
}

/* A net can take him before his next update. Release the pose before
 * either of the game's two catch processes can use the model. */
AE3_WRAP(void *, func_003126E8, (struct Ape *body)) /* monkeyProcess_createHeld */
{
    chair_catch(body);
    catch_sculptor(body);
    burst(body);
    return AE3_NEXT(func_003126E8)(body);
}
AE3_WRAP(void *, func_00312760, (struct Ape *body, s32 way, const void *place)) /* monkeyProcess_createCaptured */
{
    chair_catch(body);
    catch_sculptor(body);
    burst(body);
    return AE3_NEXT(func_00312760)(body,way,place);
}
