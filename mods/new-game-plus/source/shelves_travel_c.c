#include "twins.h"
#include "borrow.h"
#include "text_file.h"

/* All 15 rows from GalleryItem's table (US 00699830). The provisional models of the room are lettered blocks. Use the finished
 * set of the station, with the original names, so the native visibility thresholds still apply. The three game cases start their
 * motion by themselves, even when they are hidden. */
static int wanted(const char *area) { return is_here(&twins, area); }
const struct Source twins_goods = {
    wanted, NULL, NULL, "/stage/travel_a/bg.pck.sz", "/stage/travel_a/bg.pck", "/stage/travel_a", "bg", 43, 7600000, {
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
        {"a_tra_a_sarubook_obi", "tm2"}, {"a_tra_a_sarubook", "tm2"}, {"a_tra_sarubook", "i3r *"},
    }, .keep = 1
};

struct Shelf {
    const char *tag, *models[3], *line;
};
#define OBJECT(title, type, ...) {"show_" type, {__VA_ARGS__}, \
    "new_ent('GalleryItem',{name='gallery_" title "',tag_name='show_" type "',type='" type "'})\n"}
#define ITEM(type, ...) OBJECT(type,type,__VA_ARGS__)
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
    /* Like the station script, game1 and game2 take one another's cases. */
    OBJECT("game2","game1", "a_tra_game02"),
    OBJECT("game1","game2", "a_tra_game01"),
    ITEM("game3", "a_tra_game03"),
    ITEM("book", "a_tra_sarubook"),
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

/* GuideEntity reads its layouts from the current area. Supply only the
 * station's own guide package when the room has none. Keep its textures
 * until the last sign has been destroyed. */
static void *guides;
extern void func_0026DD4C(void *, void *); /* PackageReader_construct */
extern void func_0026DDC8(void *);          /* PackageReader_destruct */
extern void func_0026DF50(void *);          /* PackageReader_addResources */
extern void func_0026DF68(void *);          /* PackageReader_removeResources */

static void pictures(int add)
{
    _Alignas(16) void *reader[4];
    func_0026DD4C(reader, guides);
    if (add) func_0026DF50(reader);
    else func_0026DF68(reader);
    func_0026DDC8(reader);
}

static int labels(void)
{
    static const char path[] = "/stage/travel_a/ui_guide.pck.sz";
    void *reader = func_00252E1C();
    if (!guides && func_00252B54(reader, path)) {
        guides = func_00252B3C(reader, path, func_00252C18(reader), 0);
        if (guides) pictures(1);
    }
    return guides != NULL;
}

AE3_WRAP(void *, func_0024DC84, (void *list, const char *key)) /* FileList_findData */
{
    void *data = AE3_NEXT(func_0024DC84)(list, key);
    if (!data && guides && key && same(key, "ui_guide")) return guides;
    return data;
}

AE3_WRAP(s32, func_004DE3BC, (void *field)) /* FieldScene_end */
{
    s32 result = AE3_NEXT(func_004DE3BC)(field);
    if (guides) {
        pictures(0);
        func_00252B8C(func_00252E1C(), "/stage/travel_a/ui_guide.pck");
        guides = NULL;
    }
    return result;
}

/* One launcher per ring. Its edge detector, button handling, cancellations
 * and leave tag belong to the game. Keep the labels with their launchers. */
#define LAUNCH(key, range, kind, release) \
    "new_ent('RangeSwitch',{name='in_" key "',box_name='range_" range "',bForceCastTouch2Player=true})\n" \
    "createFeatureLauncher({name='twins_" key "',trigger_name='in_" key "',feature='gallery_" kind "',player_release='" release "'})\n"
#define SIGN(key, layout) \
    "lua_param({namespace='label_" key "'}) lua_param({uis_name='stationname_" layout "'})\n" \
    "new_ent('Guide',{name='label_" key "',tag_name='show_" key "_label'})\n"

static int filled(void)
{
    u32 at = 0;
    lines[0] = 0;
    /* The three native addCameras functions dereference every GalleryItem
     * by name, including unpurchased ones. Never start half a menu. */
    const u32 items = COUNT(shelves) - 4;
    int complete = is_borrowed(&twins_goods);
    for (u32 i = 0; i < COUNT(shelves); ++i) {
        if (i < items && !complete) continue;
        if (!safe(&shelves[i])) {
            if (i < items) complete = 0;
        } else if (!put(&at,shelves[i].line)) return 0;
    }
    if (!complete || !placed("range_book") || !placed("range_record") ||
        !placed("range_hobby") || !placed("range_super") || !placed("at_shelf") ||
        !placed("at_desk") || !placed("at_media") || !placed("player_minigame")) {
        ae3_log("Twins: gallery items or pads missing, leaving the exit open.");
        return at != 0;
    }
    if (!put(&at, LAUNCH("book","book","library","at_shelf")
                  LAUNCH("media","record","theater","at_media")
                  LAUNCH("desk","hobby","minigame","at_desk")
                  LAUNCH("games","super","minigame","player_minigame"))) return 0;
    if (placed("show_book_label") && placed("show_media_label") &&
        placed("show_games_label") && labels())
        return put(&at, SIGN("book","gallery") SIGN("media","theater")
                        SIGN("games","minigame"));
    return 1;
}
const struct Door twins_shelves = {
    .place=&twins, .area="travel_c", .prepare=filled, .decoration=1, .after=lines
};

/* Keep the station's own first-visit flags for the station. GameMenu still
 * explains an empty collection using the local disc's c_u07. */
AE3_WRAP(s32, func_0038872C, (void *slot, const char *key)) /* StationCommentSlot_startIfNew */
{
    if (in_play(&twins) && (same(key,"approach_gallery") || same(key,"approach_theatre") ||
                            same(key,"approach_game"))) return 0;
    return AE3_NEXT(func_0038872C)(slot, key);
}

static u32 visit;
static const _Alignas(16) char room[32] = "travel_c", shelf[32] = "at_shelf", desk[32] = "at_desk",
                               media[32] = "at_media", games[32] = "player_minigame";
static const char *release;

void twins_game_hint(const char *area)
{
    static u8 *copy;
    enum { capacity = 51200 };
    if (!area) return;
    if (same(area,"travel_a") || same(area,"travel_c")) visit = 0;
    if (!is_here(&twins,area)) return;
    /* The EU station has a file for each language. The originals are
     * 44,176 to 49,888 bytes. Relocation and line wrapping need a copy. */
    char path[] = "/stage/travel_a/text_uk.bin", name[] = "text_uk";
    if (ae3_disc() == AE3_EU) {
        const char *code = func_00159C20();
        name[5] = code[0];
        name[6] = code[1];
        copy_bytes(path+sizeof("/stage/travel_a/")-1, name, 7);
    } else {
        name[4] = 0;
        copy_bytes(path+sizeof("/stage/travel_a/text")-1, ".bin", 5);
    }
    void *reader = func_00252E1C();
    if (!func_00252B54(reader,path)) return;
    if (!copy) copy = ae3_memory(capacity,16);
    if (!copy || !func_00252B3C(reader,path,func_00252C18(reader),0)) return;
    s32 size;
    const u8 *data = file_in("/stage/travel_a","bin",name,&size);
    if (data && size >= (s32)sizeof(struct Header) && size <= capacity) {
        __builtin_memcpy(copy,data,size);
        wrap_game_hint(copy,size);
        func_001E825C(copy,size,"area",2);
    }
    func_00252B8C(reader,path);
}

/* The game's ItemCamera normally points at the ground floor of travel_a.
 * Keep its transitions and cursor projection. Follow the selected object's
 * actual pivot upstairs, from the near side of the desk or television. */
AE3_WRAP(void, func_0052A324, (u8 *camera)) /* ItemCamera_update */
{
    AE3_NEXT(func_0052A324)(camera);
    if (!in_play(&twins)) return;
    const char *key = (const char *)camera + 0x10;
    const u8 *item = func_0020B150(key);
    if (!item) return;
    const f32 *point = (const f32 *)(item + 0x90);
    f32 *eye = (f32 *)(camera + 0x30), *aim = eye + 4;
    for (u32 i = 0; i < 3; ++i) aim[i] = point[i];
    if (same(key,"gallery_game1") || same(key,"gallery_game2") || same(key,"gallery_game3")) {
        eye[0] = -18; eye[1] = 293; eye[2] = -17;
        aim[0] = -19; aim[1] = 263; aim[2] = -54;
    } else {
        eye[0] = aim[0] + (aim[0] < 0 ? 30 : -30);
        eye[1] = aim[1] + 25;
        eye[2] = aim[2] + (aim[2] < 0 ? 12 : -12);
    }
}

/* breakGame releases the room. The book and other viewers return via
 * createAreaScene. All three mini games return via createStageSceneAt.
 * Remember one trip in memory only, across any films and MGS fields. */
static int gallery_item(const char *screen)
{
    static const char prefix[] = "gallery_";
    for (u32 i = 0; i < sizeof prefix - 1; ++i)
        if (screen[i] != prefix[i]) return 0;
    return 1;
}

AE3_WRAP(void, func_002085B4, (const char *screen)) /* stageCommand_breakGame */
{
    if (in_play(&twins)) {
        static const _Alignas(16) char game_desk[32] = "twins_desk";
        visit = 0;
        if (same(screen,"mgs") || same(screen,"apefist") || same(screen,"apethrow")) {
            const u8 *launcher = func_0020B150(game_desk);
            const u8 *menu = launcher ? *(const u8 *const *)(launcher+0x68) : NULL;
            release = menu && menu[5] ? desk : games;
            visit = story_number();
        } else if (gallery_item(screen)) {
            release = same(screen,"gallery_dvd") || same(screen,"gallery_cd") ||
                      same(screen,"gallery_md") ? media : shelf;
            visit = story_number();
        }
    }
    AE3_NEXT(func_002085B4)(screen);
}

static int coming_back(const char *area, const char *tag)
{
    if (!visit || !same(area,"travel_a")) return 0;
    const char *expected = release == shelf ? "player_gallery" :
                           release == media ? "player_theater" : "player_minigame";
    int back = visit == story_number() && enabled(&twins) && same(tag,expected);
    visit = 0;
    return back;
}

AE3_WRAP(void *, func_0020C378, (const char *area, const char *tag)) /* createStageSceneAt */
{
    if (coming_back(area,tag)) return AE3_NEXT(func_0020C378)(room,release);
    return AE3_NEXT(func_0020C378)(area,tag);
}

AE3_WRAP(void *, func_0020C3F8, (const char *area, const char *tag)) /* createAreaScene */
{
    if (coming_back(area,tag)) return AE3_NEXT(func_0020C3F8)(room,release);
    return AE3_NEXT(func_0020C3F8)(area,tag);
}
