/* Small original lettering for the two English labels. The disc's first
 * word is "Start" or "New", and its other words have no G or w on US.
 * The other languages use the disc's first word and just the plus sign. */
#include "ground.h"

extern void func_0031A9EC(void *, s32, s32); /* tim2_writeHeader */
extern void *func_0028A31C(void); /* getTexDb */
extern s32 func_0028A3D0(void *, const char *, s32, s32);
extern void func_0028A820(void *, const char *, s32);
extern void func_0028A6C4(void *, s32, u64); /* TexDb_setUsesAlpha */
extern s32 func_002885D8(s32, const char *); /* spriteLayers_addTexture */
extern void func_00288614(s32, s32); /* spriteLayers_removeTextureAt */

struct Ink { u8 header[256]; u32 pixels[32][256]; };
static struct Ink *ink;
static _Alignas(16) const char title_name[32] = "ngp_two_stories";
static int layer, index = -1;

/* Short strokes with round ends, in a 256 by 32 strip. The first 130
 * pixels read New Game, through 192 New Game Plus, then the separate +. */
struct Stroke { u8 x, y, endX, endY; };
#define LINE(x,y,a,b) {x,y,a,b}
#define E(x) LINE(x,17,x+9,17), LINE(x+9,17,x+8,13), LINE(x+8,13,x+5,12), \
             LINE(x+5,12,x+1,14), LINE(x+1,14,x,19), LINE(x,19,x+2,22), \
             LINE(x+2,22,x+6,23), LINE(x+6,23,x+9,22)
static const struct Stroke letters[] = {
    /* New */
    {6,23,6,8},{6,8,16,23},{16,23,16,8}, E(22),
    {36,12,39,23},{39,23,43,13},{43,13,47,23},{47,23,50,12},
    /* Game */
    {76,9,71,8},{71,8,66,10},{66,10,64,15},{64,15,66,21},{66,21,71,23},
    {71,23,76,22},{76,22,76,16},{76,16,72,16},
    {82,13,87,12},{87,12,90,14},{90,14,90,23},{90,16,83,17},
    {83,17,81,20},{81,20,83,23},{83,23,87,22},{87,22,90,20},
    {96,12,96,23},{96,15,100,12},{100,12,103,13},{103,13,104,16},{104,16,104,23},
    {104,15,108,12},{108,12,111,13},{111,13,112,16},{112,16,112,23},E(117),
    /* Plus */
    {140,23,140,8},{140,8,147,8},{147,8,150,10},{150,10,150,14},
    {150,14,147,16},{147,16,140,16},{155,7,155,23},
    {161,12,161,20},{161,20,163,23},{163,23,166,23},{166,23,170,20},{170,12,170,23},
    {183,13,179,12},{179,12,176,13},{176,13,175,15},{175,15,177,17},
    {177,17,182,18},{182,18,184,20},{184,20,182,22},{182,22,179,23},{179,23,175,22},
    {210,16,224,16},{217,9,217,23}
};

/* Paint the outer edge first. Each pass includes a one-pixel fringe. */
static void stroke(struct Stroke s, f32 radius, u32 color)
{
    f32 dx = (int)s.endX - s.x, dy = (int)s.endY - s.y;
    int lo = (s.x < s.endX ? s.x : s.endX) - 5;
    int hi = (s.x > s.endX ? s.x : s.endX) + 5;
    for (int x = lo; x <= hi; ++x)
        for (int y = 1; y < 31; ++y) {
            f32 a = x - s.x, b = y - s.y;
            f32 t = (a*dx + b*dy) / (dx*dx + dy*dy);
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            a -= dx*t;
            b -= dy*t;
            if (a*a + b*b <= radius*radius) ink->pixels[y][x] = color;
        }
}

int title_ink(int number)
{
    if (ink) return index;
    ink = func_0036ED64(sizeof *ink);
    if (!ink) return -1;
    func_0031A9EC(ink, 256, 32);
    for (unsigned i = 0; i < 32; ++i)
        for (unsigned j = 0; j < 256; ++j)
            ink->pixels[i][j] = 0;
    int light = ae3_disc() == AE3_EU;
    for (unsigned i = 0; i < COUNT(letters); ++i) stroke(letters[i], 4.6f, 0x40211d91);
    for (unsigned i = 0; i < COUNT(letters); ++i) stroke(letters[i], 3.8f, 0x804029b8);
    for (unsigned i = 0; i < COUNT(letters); ++i) {
        int thin = light && letters[i].x < 200;
        stroke(letters[i], thin ? 1.05f : light ? 1.4f : 1.85f, thin ? 0x8017bbff : 0x8000cfff);
    }
    layer = number;
    int id = func_0028A3D0(func_0028A31C(), title_name, (s32)ink, 0);
    if (id >= 0) {
        func_0028A6C4(func_0028A31C(), id, 1);
        index = func_002885D8(layer, title_name);
    }
    return index;
}

void release_title_ink(void)
{
    if (!ink) return;
    if (index >= 0) func_00288614(layer, index);
    func_0028A820(func_0028A31C(), title_name, (s32)ink);
    func_0036EDE8(ink);
    ink = NULL;
    index = -1;
}
