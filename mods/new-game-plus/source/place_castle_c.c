/* The ball: five fireworks, and a couple that dances under them. The motions of the dance live in the film studio. */
#include "world.h"
#include "borrow.h"

/* The Japanese scene already dresses actor 16 in this gown. The other
 * discs have it next door. Regional costumes can also supply it in B. */
extern u8 func_0024F7E4(void *, const char *, s32 *); /* FileReaderImpl_getFileSize */
static int dress_here(const char *area)
{
    if (!same(area, "castle_b") || !world_enabled() || !not_japan()) return 0;
    s32 size;
    return ae3_disc() != AE3_US ||
           (func_0024F7E4(NULL, "debug/us/stage/castle_b/character.pck.sz", &size) && size == 498373);
}
const struct Source dress = {
    dress_here, NULL, NULL,
    "/stage/castle_c/character.pck.sz", "/stage/castle_c/character.pck", "/stage/castle_c", "character", 3, 1600000,
    {{"ape_cin_model_c", "tm2", 17472}, {"ape_cin_ribon_c", "tm2", 8256}, {"ape_cin_body_c", "i3r", 94649}}
};
void costume_for_ball(void)
{
    if (!is_borrowed(&dress) || !model_exists("ape_cin_body_c")) return;
    struct Profile *actor = profile_of("ape_cas_03");
    if (actor && actor->number == 16 && same(actor->parts[0], "ape_ldy_body_b"))
        name32(actor->parts[0], "ape_cin_body_c");
}

static int ball_here(const char *area) { return is_here(&ball, area); }
const struct Source dance = {
    ball_here, NULL, NULL, /* without them there is still the firework */
    "/cinema/static/character.pck.sz", "/cinema/static/character.pck", "/cinema/static", "character", 2, 1500000,
    {{"ape_cin_dance_c", "i3m", 12804}, {"ape_oji_dance_c", "i3m", 13292}}
};

static int ball_ready(void)
{
    char tag[] = "firework1", model[] = "a_cas_c_hanabi1", motion[] = "a_cas_c_hanabi1_anim";
    for (char i = '1'; i <= '5'; ++i) {
        tag[8] = model[14] = motion[14] = i;
        if (!placed(tag) || !fits(model, motion)) return 0;
    }
    return 1;
}
const struct Place ball = {
    .id = ball_id, .tick = "world", .stage = "castle", .area = "castle_c", .available = not_japan, .prepare = ball_ready,
    .after =
        "local function wait(s) return c_ctrl('wait',{time=s}) end\n"
        "local function launch(i,before,after)\n"
        "  local tag='firework'..i\n"
        "  local name=tag..'_cas_c'\n"
        "  local model='a_cas_c_hanabi'..i\n"
        "  new_ent('Enviroment',{name=name,tag_name=tag,model_name=model,anim_name=model..'_anim',class_name='none'})\n"
        "  local function sound(what,which)\n"
        "    return c_ctrl(what..'_entity_se',{entity_name=name,exdb_se_id='st_han_'..which..'01'})\n"
        "  end\n"
        "  new_ent('Controller',{name='se_hanabi'..i},c_order(1,wait(0.1),sound('add','fire'),sound('add','bomb'),\n"
        "    c_ctrl('trig_wait',{name='sw_cas_c_demo',flag=true}),\n"
        "    c_order(-1,wait(before),sound('kick','fire'),wait(2),sound('kick','bomb'),wait(after))))\n"
        "end\n"
        "launch(1,0.1,1) launch(2,0.7,0.8) launch(3,0.9,0.3) launch(4,1.5,0.5) launch(5,2,0.4)"
};

/* Change only the opening steps. The approach, escape and capture logic still belong to the two original monkeys. */
struct Sequence {
    s32 names, name_offset, links, link_offset, steps, offsets[10], padding;
    struct Action step[10];
    char name[10][32];
    u16 link[4], unused[4];
};
_Static_assert(sizeof(struct Sequence) == 1200, "Western castle action table");

static int ballroom(struct Sequence *file)
{
    s32 size;
    if (file_in("/stage/castle_c", "asq", "actionseq", &size) != file || size != sizeof *file ||
        file->steps != 10 || file->names != 10 || file->links != 4 || file->name_offset != 864 || file->link_offset != 1184 ||
        !same(file->name[2], "after_demo_cas_c") || !same(file->name[3], "!wait_trigger"))
        return 0;
    for (int i = 2; i <= 3; ++i) {
        struct Action *s = file->step + i;
        if (file->offsets[i] != 64 + 80 * i || !same(s->name, i == 2 ? "ape_cas_08_init" : "ape_cas_09_init") ||
            s->args != 1 || s->arg != 2 || s->verbs != 2 || s->verb != 3 ||
            s->links != 1 || s->link != i || file->link[i] != i + 6 || !motion_exists(dance.parts[i - 2].name))
            return 0;
    }
    for (int i = 2; i <= 3; ++i) {
        struct Action *s = file->step + i;
        s->from[0] = i == 2 ? -3.305743f : 1.472f;
        s->from[2] = i == 2 ? 22.52792f : 22.329f;
        s->to[0] = 1;
        s->args = s->arg = 0;
        s->verbs = 1;
        s->verb = file->link[i] = i;
        name32(file->name[i], dance.parts[i - 2].name);
    }
    return 1;
}

void ball_steps(void *table) /* hooks.c */
{
    if (is_borrowed(&dance) && !ballroom(table))
        ae3_log("The castle action table or motions differ. Keeping the original scene.");
}
