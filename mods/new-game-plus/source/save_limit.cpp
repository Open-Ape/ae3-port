#include "carry.h"
#include "mc_access.h"

// McAccess packs the running player when the desk opens. SaveData_fill
// can reject this packet but its caller writes the slot either way.
// Reject before the first card request, using the menu's own error path.
struct GZDeflator {
    void *data;
    s32 size;
};
static_assert(sizeof(SaveData) == 10240 && sizeof(SaveData::data) == 10224);
static_assert(__builtin_offsetof(McAccess, backup) == 0x2c);

AE3_WRAP(void, func_0052FB10, (McAccess *card)) // McAccess_update
{
    if (card->operation == MC_SAVE && card->step == MC_LIST_FILES && our_story()) {
        const auto *packet = card->backup;
        if (!packet || !packet->data || packet->size <= 4 ||
            static_cast<u32>(packet->size) > sizeof(SaveData::data)) {
            ae3_log("Cannot save this story. The packed data does not fit the slot.");
            card->step = MC_IDLE;
            card->error = -4649; // McAccess::BAD_REQUEST
            return;
        }
    }
    AE3_NEXT(func_0052FB10)(card);
}
