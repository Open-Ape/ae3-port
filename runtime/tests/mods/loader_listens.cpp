// Wants to know of every moment, and writes them down in the memory of the tiny game, one line for each: the letter of the mod, and what it was. ae3_setting()
// says the letter, so the same object can be several mods.
#include "ae3_mod.h"

extern "C" char D_00201000[];

namespace {

void write(const char *what, s32 number = -1)
{
    char *to = D_00201000;
    while (*to)
        to++;
    *to++ = static_cast<char>('A' + ae3_setting("letter"));
    *to++ = ' ';
    while (*what)
        *to++ = *what++;
    if (number >= 0)
        *to++ = static_cast<char>('0' + number);
    *to++ = '\n';
    *to = 0;
}

struct Object {
    explicit Object(const char *name) { write(name); }
};
Object usual("global object");
__attribute__((init_priority(300))) Object early("early object");
__attribute__((init_priority(200))) Object earliest("earliest object");

} // namespace

AE3_ON(start, (void)) { write("start"); }
AE3_ON(step, (void)) { write("step"); }
AE3_ON(input, (void)) { write("input"); }
AE3_ON(area, (const char *name)) { write(name); }
AE3_ON(before_picture, (void)) { write("before a picture"); }
AE3_ON(after_picture, (void)) { write("after a picture"); }
AE3_ON(loaded, (s32 slot)) { write("loaded ", slot); }
AE3_ON(saved, (s32 slot))
{
    write("saved ", slot);
    ae3_keep(slot, "kept", 5);
}
