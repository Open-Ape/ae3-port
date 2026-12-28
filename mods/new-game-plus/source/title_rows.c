#include "ground.h"
#include "title_menu.h"

/* Outside the input call there are still four destinations. The two
 * stories both take the game's name editor, film and character select. */
struct Point4 { f32 x,y,z,w; };
struct Grid {
    void *vtable;
    s8 *cells;
    u32 mirror;
    s32 column, row, columns, rows;
    u8 pad[0xb0-0x1c];
    s32 *texts;
    struct Point4 *places;
};
struct Slots {
    void *layouts[32];
    s32 mode[32], tracks[32], part[32];
    f32 step[32], time[32], start[32], end[32], x[32], y[32];
};
struct Title {
    u8 pad[0x23c];
    struct Slots slots;
    u8 rest[0x8f8-0x73c];
    void *editor;
    u8 tail[0xa90-0x8fc];
    struct Grid grid;
};
_Static_assert(__builtin_offsetof(struct Title, grid) == 0xa90, "title grid");
extern char D_0073F800[];       /* system values */
extern int title_ink(int layer);
extern void release_title_ink(void);

static struct Grid *main_grid;
static void *name_editor;
static _Alignas(16) struct Point4 locations[5];
static _Alignas(16) struct Point4 original_places[4];
static int plus, naming, english, texture;
static f32 word_width;
static const f32 size = .83f;
static f32 centre(int row) { return .62f + row * .0615f; }

int naming_plus(void) { return naming; }

/* A recording provides both the console clock and the exact acceptance
 * field. Character selection follows the opening film, after this step. */
extern s32 func_003C6CE0(void *); /* sceCdReadClock */
extern const char *func_0028E500(void *); /* TextEditor_getText */
u32 new_story_number(void)
{
    _Alignas(16) u8 clock[8] = {0};
    func_003C6CE0(clock);
    u32 id = 2166136261u;
    for (unsigned i = 0; i < sizeof clock; ++i) id = (id ^ clock[i]) * 16777619u;
    const char *name = func_0028E500(name_editor);
    for (unsigned i = 0; i < 32 && name[i]; ++i) id = (id ^ (u8)name[i]) * 16777619u;
    id = (id ^ ae3_field()) * 16777619u;
    return id < 2 ? id + 2 : id; /* zero is ordinary, one is a legacy save */
}
int title_survival(const void *table, const char *key)
{
    return main_grid && table == D_0073F800 && same(key,"show_survival") && ae3_setting("survival");
}

static struct Sprite *word(struct Title *title, int i)
{
    return func_0038EBA0(title->slots.layouts[i], title->slots.part[i]);
}

static void title_begin(void *object)
{
    struct Title *title = object;
    struct Grid *g = &title->grid;
    plus = 0;
    main_grid = NULL;
    if (!menu_available()) {
        static int warned;
        if (!warned) ae3_log("Could not extend the monkey map. Using the original title menu.");
        warned = 1;
        return;
    }
    if (g->rows != 4 || g->columns != 1 || !g->places || !title->slots.layouts[5]) return;
    struct Sprite *first = word(title,5);
    if (!first) return;
    texture = title_ink(first->link.layer);
    if (texture < 0) return;
    main_grid = g;
    copy_bytes(original_places, g->places, sizeof original_places);
    english = ae3_disc() == AE3_US || (ae3_disc() == AE3_EU && same(func_00159C20(), "uk"));
    word_width = (.5f - g->places[0].x) * 2 * 512 / 1.25f;
    for (int i = 4; i >= 0; --i) {
        int original = i ? i-1 : 0;
        struct Point4 p = g->places[original];
        f32 edge = (.5f - p.x) * 512;
        if (i < 2 && english) edge = (i ? 94.f : 65.f)*1.25f*.9f;
        else if (i == 1) edge += 17.f;
        else if (i == 3 && ae3_disc() == AE3_US) edge += 7.f;
        p.x = .5f - size*edge/512;
        p.y = centre(i) - .0267f;
        locations[i] = p;
    }
    for (int i = 0; i < 4; ++i) g->places[i] = locations[i ? i+1 : 0];
}

static void title_end(void)
{
    main_grid = NULL;
    plus = 0;
    release_title_ink();
}

/* Let TextMenu handle sticks, direction keys, repeat, movement, pointer
 * interpolation and the skipped Survival cell. No new layout slot. */
AE3_WRAP(s32, func_00257614, (struct Grid *g, s32 pad, s32 repeat, u8 page))
{
    if (g != main_grid) return AE3_NEXT(func_00257614)(g,pad,repeat,page);
    s8 cells[12] = {0,-1,0,-1,0,-1,0,-1,0,-1,-2,-2};
    s8 *original = g->cells;
    s32 *texts = g->texts;
    struct Point4 *old = g->places;
    cells[8] = original[6];
    g->cells = cells;
    g->places = locations;
    g->texts = NULL; /* the game's menu words are pictures */
    g->rows = 5;
    g->row = g->row ? g->row+1 : plus;
    s32 moved = AE3_NEXT(func_00257614)(g,pad,repeat,page);
    plus = g->row == 1;
    if (g->row) --g->row;
    g->rows = 4;
    g->cells = original;
    g->texts = texts;
    g->places = old;
    old[0] = locations[plus]; /* where the pointer reappears after Cancel */
    return moved;
}

static void label(struct Sprite *out, const struct Sprite *src, int row, f32 scale, f32 shift, int begin, int end)
{
    if (out->flags & 1) return;
    copy_bytes(out,src,sizeof *out);
    out->link.prev = out->link.next = NULL;
    out->link.self = out;
    out->flags = 2 | 4 | (src->flags & 0x1f0000);
    if (end) {
        out->texture = texture;
        out->texWidth = 256;
        out->texHeight = 32;
        out->u = begin/256.f;
        out->endU = end/256.f;
        out->v = 0;
        out->endV = 1;
        out->width = end-begin;
        out->height = 32;
        out->corners[0] = out->corners[4] = (end-begin)/512.f;
    }
    out->x = out->y = 0;
    out->left = .5f + shift*scale/512 - out->corners[0]*.5f;
    out->top = centre(row) - out->corners[3]*.5f;
    out->scale[0] = out->scale[1] = scale;
    if (end && english) out->scale[0] *= .9f;
    if (end && english && ae3_disc() == AE3_EU) out->scale[1] *= .85f;
    func_00288BD4(out,0,1);
}

/* The animated size and fading colours come from the native New Game
 * slot. Only the chosen copy takes its bounce. */
static void title_draw(void *object)
{
    struct Title *title = object;
    if (&title->grid != main_grid || title->slots.mode[5] >= 3 || (u8)func_00284178()) return;
    struct Sprite *first = word(title,5);
    if (!(first->flags & 8)) return;
    static struct Sprite copy[4];
    f32 bounce = first->scale[0];
    f32 a = size * (plus ? 1 : bounce), b = size * (plus ? bounce : 1);
    if (ae3_disc() == AE3_US) {
        label(&copy[0], first, 0, a, 0, 0, 132);
        label(&copy[1], first, 1, b, 0, 0, 190);
    } else if (english) {
        /* UK has the word New. Keep it on both rows, add only the ending. */
        label(&copy[0], first, 0, a, -35, 0, 0);
        label(&copy[1], first, 1, b, -61, 0, 0);
        label(&copy[2], first, 0, a, word_width*.5f, 56, 132);
        label(&copy[3], first, 1, b, word_width*.5f, 56, 190);
    } else {
        label(&copy[0], first, 0, a, 0, 0, 0);
        label(&copy[1], first, 1, b, -14, 0, 0);
        label(&copy[2], first, 1, b, word_width*.5f + 2, 201, 233);
    }
    first->flags &= ~8u;
    for (int i = 6; i <= 8; ++i) {
        if (title->slots.mode[i] >= 3) continue;
        struct Sprite *pic = word(title,i);
        pic->top = centre(i-4) - pic->corners[3]*.5f;
        pic->scale[0] *= size;
        pic->scale[1] *= size;
        if (i == 7 && ae3_disc() == AE3_US) {
            /* This disc alone spells it "Option". */
            pic->left = .25f - 6.f*pic->scale[0]/512;
            label(&copy[3], pic, 3, pic->scale[0], 32, 171, 189);
            copy[3].top += .5f/448;
        }
    }
}

/* A choice is committed only when the name editor calls resetGame.
 * Both cancel and idle demos leave without starting the selected story. */
enum { menu_open = 8, name_wait = 11, continue_open = 12, title_close = 27 };
AE3_WRAP(void, func_0022F058, (void *title, void *task)) /* Title_run */
{
    s32 step = func_0025B1E0(task);
    /* Holding the lettering while Continue reads the card shifts later
     * gameplay allocations on JP. The main menu is closed by this step.
     * Restore its four pointer positions so Cancel can open it afresh. */
    if (step == continue_open && main_grid) {
        copy_bytes(main_grid->places, original_places, sizeof original_places);
        title_end();
    }
    if (step == title_close) title_end();
    naming = step == name_wait && plus;
    name_editor = naming ? ((struct Title *)title)->editor : NULL;
    title_with_backdrop(title,task,AE3_NEXT(func_0022F058));
    name_editor = NULL;
    naming = 0;
    /* Allocate the lettering after the title has finished loading.
     * Allocating it during creation changes later gameplay addresses. */
    if (step == menu_open && !main_grid) title_begin(title);
    if (step != title_close) title_draw(title);
}
