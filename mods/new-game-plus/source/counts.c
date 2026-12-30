#include "counts.h"

/* The extra rooms extend the stage. A guest here changes the count, never
 * the destination of a door. Ordinary catches and the original ends stay native. */
int passage_guest(const struct Place *p)
{
    return p->id == tunnel_id || p->id == harbour_id || p->id == palace_id || p->id == hall_id;
}

static const struct Place *last;
static int caught;

void counts_begin(void)
{
    last = NULL;
}

void counts_named(int number)
{
    const struct Place *p;
    last = NULL;
    if (by_number(number, &p) && passage_guest(p) && playable() && story_mode() && is_here(p, func_00207F78())) {
        last = p;
        caught = number;
    }
}

int counts_cleared(int cleared)
{
    const struct Place *p = last;
    last = NULL;
    if (p && D_00649910[0xcc + caught] && is_here(p, func_00207F78())) return 0;
    return cleared;
}

/* A second line made from ss_saru. The layout, its texture coordinates and
 * its sprite links belong to the original counter. Only read them. */
struct Gate {
    void *layout;
    f32 lastFrame, frame, slide[6];
    s32 head, tens, ones, slash, allTens, allOnes, hundreds, allHundreds, specter;
    u8 isSpecter;
};
struct TextureKey { f32 time, left, top, right, bottom; };
extern s32 D_0073FF28;
extern const char D_0073FF50[][64];
extern const struct TextureKey *func_0038E6CC(void *, s32, f32); /* Layout_getTextureKey */

/* Sprite corners are fractions of the 512 by 448 layout. Stamp each
 * picture about its centre without inheriting its separate slide. */
static void part(struct Sprite *pic, struct Gate *row, int index, int digit, f32 x, f32 y, f32 scale)
{
    const struct Sprite *src = func_0038EBA0(row->layout, index);
    if (!src || (pic->flags & 1)) return;
    pic->vtable = src->vtable;
    pic->flags = 2 | 4; /* one frame, shown. The layer unlinks it after drawing. */
    pic->link.layer = src->link.layer;
    pic->link.self = pic;
    copy_bytes(&pic->x, &src->x, 0x8c-8);
    copy_bytes(&pic->texture, &src->texture, 8);
    pic->flags |= src->flags & 0x1f0000; /* widescreen anchor */
    if (digit >= 0) {
        const struct TextureKey *key = func_0038E6CC(row->layout,index,(f32)digit);
        pic->u = key->left + .004f; pic->v = key->top + .004f;
        pic->endU = key->right - .004f; pic->endV = key->bottom - .004f;
    }
    pic->x = pic->y = 0;
    pic->left = x - pic->corners[0] * .5f;
    pic->top = y - pic->corners[3] * .5f;
    pic->scale[0] = pic->scale[1] = scale;
    func_00288BD4(pic,0,1);
}

AE3_WRAP(void, func_0053E198, (struct Gate *row)) /* MonkeyCount_slideIn */
{
    AE3_NEXT(func_0053E198)(row);
    if (!playable() || row->isSpecter || (unsigned)D_0073FF28 >= 28) return;
    const char *stage = D_0073FF50[D_0073FF28];
    int total = 0, caughtHere = 0;
    EACH_PLACE(p)
        if (enabled(*p) && same((*p)->stage,stage))
            EACH_APE(m,*p)
                if (counts(*p,m->number)) {
                    ++total;
                    caughtHere += !!D_00649910[0xcc + m->number];
                }
#ifdef NGP_TEST_BUILD
    static int shown = -1;
    int state = (D_0073FF28*10+total)*10+caughtHere;
    if (state != shown) {
        shown = state;
        ae3_log("Counts gate %s %d/%d",stage,caughtHere,total);
    }
#endif
    /* The sixth slide starts farthest out and decays slowest. Its value
     * never quite reaches zero. Wait until the shift used this picture
     * was less than half a layout pixel (slideIn already multiplied by .89). */
    if (!total || row->slide[5] > .89f * .5f / 512 || (u8)func_00284178()) return;
    const struct Sprite *slash = func_0038EBA0(row->layout, row->slash);
    if (!slash) return;
    /* At the top of a bounce there is less than one small digit's worth
     * of space below the count. Stack above it, with both slashes aligned. */
    const f32 x = slash->left + slash->corners[0] * .5f, y = slash->top - 20.f/448;
    static struct Sprite line[4];
    part(&line[0], row, row->head, -1, x - 46.f/512, y, .68f);
    part(&line[1], row, row->ones, caughtHere, x - 20.f/512, y, .75f);
    part(&line[2], row, row->slash, -1, x, y, .75f);
    part(&line[3], row, row->allOnes, total, x + 20.f/512, y, .75f);
}
