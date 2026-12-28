#include "block.h"
#include "title_menu.h"

extern void func_002B5640(void *);      /* TextMessage_construct */
extern void func_002B5700(void *);      /* TextMessage_destruct */

struct Message {
    f32 position[4], scale[4];
    u8 rest[0x30];
};
struct Preview {
    u8 beforeName[0x20];
    struct Message name;
};
static struct Preview *preview;
static _Alignas(16) struct Message label;
static struct Message *displayed_name;

static const char *mode_name(void)
{
    if (ae3_disc() == AE3_JP) return "はじめから＋";
    if (ae3_disc() == AE3_EU) {
        const char *lang = func_00159C20();
        if (same(lang,"fr")) return "Nouveau +";
        if (same(lang,"de")) return "Neu +";
        if (same(lang,"it")) return "Nuovo +";
        if (same(lang,"es")) return "Nuevo +";
    }
    return "New Game Plus";
}

void clear_slot_label(void)
{
    if (!displayed_name) return;
    displayed_name = NULL;
    func_002B5700(&label);
}

AE3_WRAP(void, func_002B5AB0, (struct Message *message)) /* TextMessage_remove */
{
    if (message == displayed_name) clear_slot_label();
    AE3_NEXT(func_002B5AB0)(message);
}

/* Both Save and Continue display the selected slot in this panel. Empty
 * slots have no name and no mode. The original player returns on exit. */
AE3_WRAP(void, func_00530544, (struct Preview *panel)) /* DataSelect_updatePlayInfo */
{
    clear_slot_label();
    preview = panel;
    AE3_NEXT(func_00530544)(panel);
    preview = NULL;
}

/* At this point the slot has been decoded into both the player and the
 * saved variables. Do not mark the live story just by looking at a slot. */
AE3_WRAP(void, func_002B592C, (struct Message *message, const char *letters)) /* TextMessage_showText */
{
    AE3_NEXT(func_002B592C)(message, letters);
    if (!preview || message != &preview->name || !marked_story()) return;
    func_002B5640(&label);
    /* A twelve-letter name can fill the entire row up to 99:59.
     * The left end of the button strip is free in every language. */
    label.position[0] = 42;
    label.position[1] = 407;
    label.scale[0] = label.scale[1] = .58f;
    AE3_NEXT(func_002B592C)(&label, mode_name());
    displayed_name = message;
}
