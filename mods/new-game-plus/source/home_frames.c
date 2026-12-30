#include "world.h"
#include "borrow.h"

/* GalleryMenu_loadLayouts selects the _b or _g layout by playerStatus.character.
 * Use that same choice for the short and tall frames. Aki keeps her portrait. */
struct Frame { u8 before_scale[0x22]; u8 scale_keys, texture_keys; u8 rest[0x64]; void *layout; };
struct Comment { f32 place[4]; void *pictures[2]; };
struct Picture { const char *name, *kind; void *data; s32 size; };
extern struct Frame *func_002A8FFC(void *, const char *); /* LayoutSet_findText */
extern void func_002A8930(struct Frame *, u8);           /* AnimatedLayout_show */
extern s32 func_0038E408(void *, const char *);           /* Layout_findPicture */
extern s32 func_002885D8(s32, const char *);             /* spriteLayers_addTexture */
extern void func_0038D950(void *, s32, const char *, s32); /* Layout_setPictureTexture */
extern void func_0038EDF4(void *, s32, f32, f32, f32, f32); /* Layout_setPictureTexturePart */
extern void func_0038F998(void *, s32, f32, f32);         /* Layout_setPictureScale */
extern void func_0038DA5C(void *, s32);                   /* Layout_clearFlags */
extern void func_0038DA38(void *, s32, s32);              /* Layout_setPictureFlags */
extern void *func_0028A31C(void);                         /* getTexDb */
extern s32 func_0028A508(void *, const char *);           /* TexDb_findText */
extern void func_0028A554(void *, s32, s32 *, s32 *);     /* TexDb_getSize */
extern s32 func_0028A598(void *);                         /* TexDb_getCount */
extern s32 func_0028A3D0(void *, const char *, s32, s32); /* TexDb_add */
extern void func_0028A820(void *, const char *, s32);   /* TexDb_remove */
extern void func_0026DD4C(void *, void *);               /* PackageReader_construct */
extern void func_0026DDC8(void *);                       /* PackageReader_destruct */
extern void func_0026DF38(void *, const char *, void *); /* PackageReader_getSection */
extern void func_0026D030(void *);                       /* PackageSection_construct */
extern void func_0026D0D0(void *);                       /* PackageSection_destruct */
extern s32 func_0026D120(void *);                        /* PackageSection_getCount */
extern struct Picture *func_0026D214(void *, s32);       /* PackageSection_getEntry */

/* Layout_setPictureTexture expects an available slot. Check the size
 * and reserve that slot before changing any of the original pictures. */
static int use_picture(const char *name, s32 rows, s32 layer)
{
    void *table = func_0028A31C();
    s32 index = func_0028A508(table, name), width, height;
    if (index < 0) return 0;
    func_0028A554(table, index, &width, &height);
    return width == 512 && height == rows && func_002885D8(layer, name) >= 0;
}

/* The nine sliding parts and gallery_title keep their original places.
 * Trim the outermost transparent row to avoid a line at the filtered edge. */
void gallery_frame(void *layouts)
{
    const u32 hero = *(const u32 *)D_00649910;
    if (hero > 1) return;
    const char *art = hero ? "ui_g_textwindow_s" : "ui_b_textwindow_s";
    struct Frame *frame = func_002A8FFC(layouts, "ui_gallery_window");
    if (!frame || !frame->layout) return;
    static const char names[][4] = {"w00","w01","w02","w10","w11","w12","w20","w21","w22"};
    s32 parts[9];
    for (int i = 0; i < 9; i++) {
        parts[i] = func_0038E408(frame->layout, names[i]);
        if (parts[i] < 0) return;
    }
    if (!use_picture(art, 80, 24)) return;
    /* Trim the transparent sides to 368 columns. Leave the
     * corners 32 pixels wide and high, stretch the centre to fit the label. */
    static const f32 x[] = {72,104,408,440}, y[] = {1,32,48,79};
    for (int i = 0; i < 9; i++) {
        const int col = i % 3, row = i / 3;
        func_0038D950(frame->layout, parts[i], art, 24);
        func_0038EDF4(frame->layout, parts[i], x[col]/512.f, y[row]/80.f,
                      x[col+1]/512.f, y[row+1]/80.f);
    }
    ae3_log("Home: %s", art);
}

static struct Comment *owner;
static const char *borrowed_name;
static void *borrowed_picture;
static const char packed[] = "/etc/title/ui_title.pck.sz";
static const char path[] = "/etc/title/ui_title.pck";

/* The static package contains the boy's frame. For a missing picture,
 * ask for the title package only during this comment, and register
 * just the one TIM2. The package takes 464432 bytes when unpacked. */
static int frame_ready(struct Comment *comment, const char *name)
{
    void *table = func_0028A31C();
    if (func_0028A508(table, name) >= 0) return 1;
    s32 bytes;
    void *reader = func_00252E1C();
    if (func_0036EED0() < 1200000 || func_0028A598(table) >= 510 ||
        !func_00252B54(reader, packed) || file_in("/etc/title", "pck", "ui_title", &bytes)) return 0;
    void *data = func_00252B3C(reader, packed, func_00252C18(reader), 0);
    if (!data) return 0;
    void *package, *pictures;
    func_0026DD4C(&package, data);
    func_0026D030(&pictures);
    func_0026DF38(&package, "tm2", &pictures);
    for (s32 i = 0; i < func_0026D120(&pictures); ++i) {
        const struct Picture *entry = func_0026D214(&pictures, i);
        if (entry->size == 87104 && same(name, entry->name) &&
            func_0028A3D0(table, name, (s32)entry->data, 0) >= 0) {
            owner = comment;
            borrowed_name = name;
            borrowed_picture = entry->data;
            break;
        }
    }
    func_0026D0D0(&pictures);
    func_0026DDC8(&package);
    if (!owner) func_00252B8C(reader, path);
    return owner != NULL;
}

AE3_WRAP(void, func_00387D40, (struct Comment *comment)) /* StationComment_loadPictures */
{
    AE3_NEXT(func_00387D40)(comment);
    if (owner || !world_enabled() || !same(func_00207F78(), "travel_a")) return;
    const u32 hero = *(const u32 *)D_00649910;
    if (hero > 1) return;
    const char *name = hero ? "ui_g_textwindow_l" : "ui_b_textwindow_l";
    struct Frame *window = func_002A8FFC(comment->pictures, "ui_tel_talkwindow");
    struct Frame *tail = func_002A8FFC(comment->pictures, "ui_tel_lefttalk");
    if (!window || !window->layout || !tail) return;
    void *layout = window->layout;
    s32 centre = func_0038E408(layout, "talk00");
    enum { station_layer = 25, shown = 4, once = 8 };
    if (centre < 0 || !frame_ready(comment, name) || !use_picture(name, 168, station_layer)) return;
    /* Replace the cloud and its tail with one picture. Keep the native
     * centre of talk00 (416 x 96 in a 512 x 448 picture). The extra
     * margin keeps the notches away from the text and reading aids.
     * The layout supplies its own PAL height and widescreen transform. */
    func_002A8930(tail, 0);
    func_0038DA5C(layout, shown | once);
    func_0038DA38(layout, centre, shown);
    window->scale_keys = window->texture_keys = 0;
    func_0038D950(layout, centre, name, station_layer);
    /* Leave one transparent row at each edge outside the sample.
     * Filtering at 0 or 1 can pull in the next texture on a tall picture. */
    func_0038EDF4(layout, centre, 0, 1.f/168.f, 1, 167.f/168.f);
    func_0038F998(layout, centre, 532.f/416.f, 174.f/96.f);
    ae3_log("Home: %s", name);
}

AE3_WRAP(void, func_00387F10, (struct Comment *comment)) /* StationComment_freePictures */
{
    AE3_NEXT(func_00387F10)(comment);
    if (owner != comment) return;
    func_0028A820(func_0028A31C(), borrowed_name, (s32)borrowed_picture);
    func_00252B8C(func_00252E1C(), path);
    borrowed_picture = NULL;
    borrowed_name = NULL;
    owner = NULL;
}
