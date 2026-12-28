#include "world.h"
#include "title_menu.h"

extern const char *D_006487D8[];          /* title_backdropPaths */
extern const char *D_006488E0[][5][16]; /* title_apeParts */
extern s32 D_00647CAC;                   /* title_demoNumber */

/* The same castle is shown twice in the title rotation (0 and 5). Its
 * night cast has different particle effects and consumes different random
 * numbers. Keep the original opening for a clean start, use night on
 * returning from Plus or on the repeat. Demo 10 keeps its own pattern. */
void title_with_backdrop(void *title, void *task, void (*next)(void *, void *))
{
    const char *path = D_006487D8[0];
    if (!ae3_setting("world") || func_0025B1E0(task) != 0 ||
        !(D_00647CAC == 5 || (D_00647CAC == 0 && our_story())) ||
        !path || !same(path, "etc/title/bg_a") ||
        func_0036EED0() < 1024 * 1024 ||
        !func_00252B54(func_00252E1C(), "/etc/title/bg_f/bg.pck.sz") ||
        !func_00252B54(func_00252E1C(), "/etc/title/bg_f/character.pck.sz")) {
        next(title,task);
        return;
    }
    const char *saved[5][16];
    copy_bytes(saved, D_006488E0[0], sizeof saved);
    D_006487D8[0] = "etc/title/bg_f";
    copy_bytes(D_006488E0[0], D_006488E0[5], sizeof saved);
    next(title,task);
    copy_bytes(D_006488E0[0], saved, sizeof saved);
    D_006487D8[0] = path;
    ae3_log("Home: title bg_f");
}
