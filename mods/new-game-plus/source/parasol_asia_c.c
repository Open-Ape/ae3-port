#include "village.h"

AE3_WRAP(void, func_005C8DA4, (u8 *self)) /* ButtonEntity_changeState */
{
    int ours = enabled(&palace) && same((char *)self+0x10,"sw_toguru_asi_c") &&
               playable() && same(func_00207F78(),palace.area);
    if (ours && self[0x254]) return;
    AE3_NEXT(func_005C8DA4)(self);
    if (ours) solve(&palace,0);
}
