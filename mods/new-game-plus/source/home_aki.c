/* Only the game's comment
 * player owns the text, recording, skip controls and duration. */
#include "world.h"
#include "own_words.h"

extern void func_0020AD90(void *, s32, s32, s32, s32); /* EntityKinds_constructFromFour */
extern void func_0020B0E4(s32);                         /* entities_setRunningKinds */
extern void func_002A9084(void *, u8);                  /* LayoutSet_showAll */
extern void func_002A81D4(void *, u8);                  /* PointCursor_setShown */
extern f32 func_001E74AC(void *, f32);                  /* TextLabel_setOpacity */
extern void func_003887E8(void **, const char *, const char *); /* StationCommentSlot_add */
extern void func_00388780(void **);                     /* StationCommentSlot_update */
extern void func_00388608(void **);                     /* StationCommentSlot_destruct */
extern void *func_003704E8(s32);                        /* SHandle_h2p */
extern void func_001E71B0(void *);                      /* TextLabel_goOn */
extern s32 D_0073B798;                                  /* stageClear_monkeysFrames */

extern const struct Place hall;
static void *gallery_line, *line;
static int topic;
static f32 pending;
static const _Alignas(16) char thanks_file[32] = "ngp_thanks";
const struct Place aki_station = {
    .id = aki_station_id, .tick = "aki", .stage = "travel", .area = "travel_a"
};
static int report, opened, waiting;
static int spoken;
static f32 quiet;

/* The hall's own script says it, not the visit. */
static int robot_beaten(void) { return playable() && enabled(&hall) && place_flags(&hall)[1] != 0; }

/* Europe's five versions have this recording, but only Japanese words for it. Ours stand in a file of texts of
 * their own, which comes and goes with the texts of the area. */
static const _Alignas(16) char pilot_file[32] = "ngp_pilot";
void home_texts(const char *area) /* hooks.c: the texts of this area are there, or they go (NULL) */
{
    static struct OwnWords words;
    static const struct OwnPage page = {"c_b10_01", -101};
    if (ae3_disc() != AE3_EU) return;
    if (!area) own_words_go(pilot_file);
    else if (same(area, "travel_a") && world_enabled() && !heard(HEARD_PILOT)) own_words(&words, pilot_file, "c_b10", &page, 1);
}

static int begin(void **slot, int topic, const char *file, const char *key)
{
    if (heard(topic) || !func_001E85CC(file, key))
        return 0;
    func_003887E8(slot, file, key);
    if (!*slot)
        return 0;
    if (topic == HEARD_BOOK || topic == HEARD_PILOT) {
        hear(topic);
        ae3_log("Home: %s of %s at %u", key, file, ae3_field());
    }
    return 1;
}

struct Entry { const char *name; u8 rest[20]; };
struct Gallery {
    void *methods;
    struct Entry *items;
    s32 count;
    u8 before_index[0xA4];
    s32 index;
    u8 before_leaving[0x5E];
    u8 leaving, pad;
    void **layout;
    s32 title;
};

void gallery_frame(void *layouts);

/* The station gallery package also serves the training screens, where
 * the menu has no items and the names sit on a different panel. */
AE3_WRAP(void, func_0029AD68, (struct Gallery *menu, s32 file)) /* GalleryMenu_loadLayouts */
{
    AE3_NEXT(func_0029AD68)(menu, file);
    enum { station_gallery = 1 };
    if (file == station_gallery && menu->items && menu->layout && world_enabled())
        gallery_frame(menu->layout);
}

/* ExhibitMenu calls choose only after its own approach dialogue ends.
 * Hold the accepted transition to the book, never a cancellation. */
AE3_WRAP(void, func_0029B2B4, (struct Gallery *menu))
{
    if (gallery_line) {
        func_00388780(&gallery_line);
        if (!gallery_line) menu->leaving = 1;
        return;
    }
    AE3_NEXT(func_0029B2B4)(menu);
    if (menu->leaving && menu->items && menu->index >= 0 && menu->index < menu->count &&
        same(menu->items[menu->index].name, "gallery_book") &&
        same(func_00207F78(), "travel_a") && world_enabled() && begin(&gallery_line, HEARD_BOOK, "area", "c_s13")) {
        func_002A9084(menu->layout, 0);
        func_002A81D4(menu->layout[1], 0); /* LayoutSet.cursor */
        void *title = func_003704E8(menu->title);
        if (title) func_001E74AC(title, 0);
        menu->leaving = 0;
    }
}

AE3_WRAP(void, func_0052B880, (void *menu)) /* ExhibitMenu_close */
{
    if (gallery_line) {
        func_00388608(&gallery_line);
        gallery_line = NULL;
    }
    AE3_NEXT(func_0052B880)(menu);
}

static void freeze(int which)
{
    s32 kinds;
    topic = which;
    func_0020AD90(&kinds, 1, 5, 0, 0);
    func_0020B0E4(kinds);
}

int greet_twins(const char *file)
{
    if (!begin(&line, -1, file, "c_s07")) return 0;
    freeze(-1);
    return 1;
}

/* TextFile_update gives the file its name on its first turn in the task tree. */
static int thanks_begin(void)
{
    static struct OwnWords words;
    static const struct OwnPage pages[] = {{"<tag stream%play%phone_001>", 1}, {"<tag stream%play%phone_002>", 2}};
    if (!is_here(&aki_station, func_00207F78()) || !playable() || heard(HEARD_THANKS) ||
        !(u8)func_00236908() || !D_00649910[0xcc + 362] || func_001E85CC(thanks_file, "return") ||
        !own_words(&words, thanks_file, "return", pages, 2)) return 0;
    pending = 2.0f;
    freeze(HEARD_THANKS);
    return 1;
}

void home_close(void)
{
    if (!line && !pending) return;
    if (line) func_00388608(&line);
    line = NULL;
    pending = 0;
    if (topic == HEARD_THANKS) own_words_go(thanks_file);
    func_0020B0E4(-1);
}

/* Only start on StageStarting -> StagePlaying, after the last story event. */
AE3_WRAP(void *, func_004D8148, (void *starting))
{
    void *next = AE3_NEXT(func_004D8148)(starting);
    if (!next || line || pending) return next;
    if (robot_beaten() && same(func_00207F78(), "travel_a") && world_enabled() &&
        begin(&line, HEARD_PILOT, ae3_disc() == AE3_EU ? pilot_file : "area", "c_b10")) {
        spoken = 0;
        quiet = 0;
        freeze(HEARD_PILOT);
    } else thanks_begin();
    return next;
}

/* In Europe the page turns by itself when the recording is over, or if none came at all. A button turns it as well. */
static void turn_page(void)
{
    void *label = func_003704E8(*(s32 *)((u8 *)line + 0x18));
    if (func_0035E55C(1)) {
        spoken = 1;
        quiet = 0;
    } else if ((quiet += D_00635488) >= (spoken ? 1.0f / 3.0f : 4.0f)) {
        if (label) func_001E71B0(label);
        spoken = 0;
        quiet = 0;
    }
}

/* Pilot, thanks and greeting run in that order, one station comment at a time. */
int twins_begin(void);
int home_page(void)
{
    if (pending) {
        if (func_001E85CC(thanks_file, "return") && !(u8)func_0035E55C(0))
            begin(&line, HEARD_THANKS, thanks_file, "return");
        else if (pending > D_00635488) {
            pending -= D_00635488;
            return 1;
        }
        if (!line) {
            home_close();
            return 1;
        }
        pending = 0;
        ae3_log("Thanks: begin at %u", ae3_field());
    }
    if (!line && !twins_begin()) return 0;
    if (topic == HEARD_PILOT && ae3_disc() == AE3_EU) turn_page();
    func_00388780(&line);
    if (line || (topic == HEARD_PILOT && thanks_begin())) return 1;
    if (topic == HEARD_THANKS) {
        own_words_go(thanks_file);
        hear(HEARD_THANKS);
        ae3_log("Thanks: end at %u", ae3_field());
    }
    func_0020B0E4(-1);
    return 1;
}

/* No gesture 06 exists. Keep the ordinary result gesture and RNG.
 * The recording is opened in frame 0 and spoken from frame 80. START can
 * end the report before that: then she has not said it, and says it at the
 * next one. */
AE3_WRAP(void, func_0022AFE8, (void)) /* stageClear_showMonkeys */
{
    opened = 0;
    report = !heard(HEARD_RESULT) && world_enabled();
    AE3_NEXT(func_0022AFE8)();
    report = 0;
    if (D_0073B798 == 1) waiting = opened;
    if (waiting && D_0073B798 > 80) {
        hear(HEARD_RESULT);
        waiting = 0;
    }
}

AE3_WRAP(s32, func_0035E404, (const char *name)) /* SoundStream_open */
{
    if (report && name && (same(name,"result_02") || same(name,"result_03") || same(name,"result_07"))) {
        s32 stream = AE3_NEXT(func_0035E404)("result_06");
        if (stream >= 0) {
            opened = 1;
            report = 0;
            ae3_log("Home: result_06 in place of %s at %u", name, ae3_field());
            return stream;
        }
    }
    return AE3_NEXT(func_0035E404)(name);
}
