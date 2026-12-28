#include "twins.h"
#include "borrow.h"

/* All 14 non-book rows from GalleryItem's table (US 00699830). The provisional models of the room are lettered blocks. Use the finished
 * set of the station, with the original names, so the native visibility thresholds still apply. The three game cases start their
 * motion by themselves, even when they are hidden. */
static int wanted(const char *area) { return is_here(&twins, area); }
const struct Source twins_goods = {
    wanted, NULL, NULL, "/stage/travel_a/bg.pck.sz", "/stage/travel_a/bg.pck", "/stage/travel_a", "bg", 40, 7600000, {
        {"a_tra_game01", "i3m"}, {"a_tra_game02", "i3m"}, {"a_tra_game03", "i3m"}, {"i_tra_a_komono06", "tm2"}, {"i_tra_cd", "tm2"},
        {"a_tra_game01", "i3r *"}, {"a_tra_game02", "i3r *"}, {"a_tra_game03", "i3r *"}, {"a_tra_a_card", "tm2"},
        {"a_tra_a_setteigazou", "tm2"}, {"a_tra_zako01", "i3r *"}, {"a_tra_a_case", "tm2"}, {"a_tra_a_garasu", "tm2"},
        {"a_tra_body01", "i3r *"}, {"a_tra_a_diary", "tm2"}, {"a_tra_a_kamirui", "tm2"}, {"a_tra_diary01", "i3r *"},
        {"a_tra_a_hinto", "tm2"}, {"a_tra_hint01", "i3r *"}, {"a_tra_a_hinto2", "tm2"}, {"a_tra_hint02", "i3r *"},
        {"a_tra_a_himitusyasin", "tm2"}, {"a_tra_file01", "i3r *"}, {"a_tra_a_ayasiisyasin", "tm2"}, {"a_tra_file02", "i3r *"},
        {"a_tra_file03", "i3r *"}, {"a_tra_file04", "i3r *"}, {"a_tra_a_video", "tm2"}, {"a_tra_a_video03", "tm2"},
        {"a_tra_video01", "i3r *"}, {"a_tra_a_video02", "tm2"}, {"a_tra_video02", "i3r *"}, {"a_tra_video03", "i3r *"},
        {"a_tra_a_cd1", "tm2"}, {"a_tra_cd01", "i3r *"}, {"a_tra_cd02", "i3r *"}, {"a_tra_cd03", "i3r *"}, {"a_tra_a_majin", "tm2"},
        {"f_sw_majinstg", "tm2"}, {"a_tra_md01", "i3r *"},
    }, .keep = 1
};

struct Shelf {
    const char *tag, *models[3], *line;
};
#define ITEM(type, ...) {"show_" type, {__VA_ARGS__}, \
    "new_ent('GalleryItem',{name='twins_" type "',tag_name='show_" type "',type='" type "'})\n"}
#define TV(n) {"tag_monita" n, {"a_tra_c_monita0" n}, \
    "new_ent('Collidable',{name='twins_tv" n "',tag_name='tag_monita" n "',model_name='a_tra_c_monita0" n "'})\n"}
static const struct Shelf shelves[] = {
    ITEM("dvd", "a_tra_video01", "a_tra_video02", "a_tra_video03"),
    ITEM("md", "a_tra_md01"),
    ITEM("cd", "a_tra_cd01", "a_tra_cd02", "a_tra_cd03"),
    ITEM("file1", "a_tra_file01"),
    ITEM("file2", "a_tra_file02"),
    ITEM("file3", "a_tra_file03"),
    ITEM("file4", "a_tra_file04"),
    ITEM("zako", "a_tra_zako01"),
    ITEM("diary", "a_tra_diary01"),
    ITEM("body", "a_tra_body01"),
    ITEM("map", "a_tra_hint01", "a_tra_hint02"),
    ITEM("game1", "a_tra_game02"),
    ITEM("game2", "a_tra_game01"),
    ITEM("game3", "a_tra_game03"),
    TV("0"), TV("1"), TV("2"), TV("3")
};

/* GalleryItem writes to the visibility byte of unowned models unconditionally.
 * Check even the third size on the first visit with nothing bought. */
static int safe(const struct Shelf *s)
{
    if (!placed(s->tag)) return 0;
    if (s->tag[5]=='g' && s->tag[0]=='s' && !motion_exists(s->models[0])) return 0;
    for (u32 i = 0; i < COUNT(s->models) && s->models[i]; ++i)
        if (!model_exists(s->models[i])) return 0;
    return 1;
}

static char lines[8192];
static int put(u32 *at, const char *text)
{
    while (*text) {
        if (*at >= sizeof(lines)-1) return 0;
        lines[(*at)++] = *text++;
    }
    lines[*at] = 0;
    return 1;
}

/* asked when the room is set up: what is there to stand on its shelves */
static int filled(void)
{
    u32 at = 0;
    lines[0] = 0;
    for (u32 i = 0; i < COUNT(shelves); ++i) {
        if (!is_borrowed(&twins_goods) && i < 14) continue;
        if (safe(&shelves[i]) && !put(&at,shelves[i].line)) return 0;
    }
    return at != 0;
}
const struct Door twins_shelves = {
    .place=&twins, .area="travel_c", .prepare=filled, .after=lines
};
