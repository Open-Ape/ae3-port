/* Three of our areas have no blue phone. Its model, its motion and its two pictures lie in a small package of the lessons, which is
 * on every disc. */
#include "calls.h"
#include "borrow.h"

static int wanted(const char *area)
{
    for (const struct Call *c = call_sites; c->place; ++c)
        if (c->borrow && call_is_for(c, area))
            return 1;
    return 0;
}

static int there(void)
{
    static const _Alignas(16) char model[32] = "itm_b_telephone", clip[32] = "itm_b_telephone_open";
    return func_00253260(func_00253074(), model) >= 0 && func_0031B7BC(clip) >= 0;
}

const struct Source blue_phone = {
    wanted, there, NULL, "/stage/tg_ton/character.pck.sz", "/stage/tg_ton/character.pck", "/stage/tg_ton", "character", 4, 300000,
    {{"itm_b_tel_flash", "tm2", 640}, {"itm_tel_body_blue", "tm2", 9280},
     {"itm_b_telephone", "i3r", 26498}, {"itm_b_telephone_open", "i3m", 396}}
};

int call_has_model(void)
{
    if (there()) return 1;
    ae3_log("There is no blue phone in %s.", func_00207F78());
    return 0;
}
