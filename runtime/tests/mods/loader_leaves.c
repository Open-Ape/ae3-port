/* Its functions end with a jump, whatever the compiler is told, so nothing of them is on the stack any more when something goes wrong behind it. */
#include "ae3_mod.h"

extern s64 func_00100060(const s32 *place); /* reads there */

AE3_WRAP(s64, func_001000E0, (const s32 *place)) { __attribute__((musttail)) return func_00100060(place); }

__attribute__((naked)) AE3_ON(step, (void)) { __asm__("mov $0x40000000, %edi\n\tjmp func_00100060"); }
__attribute__((naked)) AE3_ON(input, (void)) { __asm__("mov $0x40000000, %eax\n\tjmp *%rax"); }
