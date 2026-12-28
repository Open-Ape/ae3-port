#include "ground.h"

/* The pause menu names the stage with the picture ui_stagename, which lies in the package of each area. A place from the Japanese disc brings the Japanese
 * one along. It gets the one of the area in front of it instead: the same stage, from the player's own disc, in their language. */
extern void *_Znwj(u32);
extern void _ZdlPv(void *);

enum { limit = 16384 };                 /* 3,200 bytes in the American version; 15,488 in Europe, five names below one another */
static u8 *kept, *lent;                 /* beside the game's memory, and the copy inside it, from where the graphics chip fetches it */
static s32 given;                       /* the picture of the package that waits meanwhile */
static u32 bytes;
static char owner[32];

static int name_picture(const char *name) { return ae3_disc() != AE3_JP && same(name, "ui_stagename"); }

static int same_stage(const char *a, const char *b)
{
    while (*a && *a == *b && *a != '_') ++a, ++b;
    return *a == '_' && *b == '_';
}

static void keep(const char *area, const u8 *picture)
{
    u32 size = *(const u32 *)(picture + 16) + 16;
    if (*(const u32 *)picture != 0x324d4954 || *(const u16 *)(picture + 6) != 1 || size > limit) return; /* TIM2, one picture */
    if (!kept) kept = ae3_memory(limit, 16);
    if (!kept) return;
    copy_bytes(kept, picture, size);
    bytes = size;
    name32(owner, area);
}

AE3_WRAP(s32, func_0028A3D0, (void *table, const char *name, s32 picture, s32 front)) /* TexDb_add */
{
    if (picture && our_story() && name_picture(name)) {
        const char *area = func_00207F78();
        const struct Place *p = by_area(area);
        if (!p || !p->world) keep(area, (const u8 *)picture);
        else if (!lent && bytes && same_stage(owner, area) && (lent = _Znwj(bytes))) {
            copy_bytes(lent, kept, bytes);
            given = picture;
            picture = (s32)lent;
        }
    }
    return AE3_NEXT(func_0028A3D0)(table, name, picture, front);
}

AE3_WRAP(void, func_0028A820, (void *table, const char *name, s32 picture)) /* TexDb_remove */
{
    int ours = lent && picture == given && name_picture(name);
    AE3_NEXT(func_0028A820)(table, name, ours ? (s32)lent : picture);
    if (!ours) return;
    _ZdlPv(lent);
    lent = NULL;
}
