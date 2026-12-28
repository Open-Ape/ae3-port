/* A thread, a handler for the picture's interrupt, and a loop that waits for it, all of it in a mod. The test begins with loader_threads(), as the game begins
 * with its own first function. */
#include "ae3_mod.h"

struct parameters { /* of a thread, as in the kernel's calls */
    s32 status;
    void (*function)(u64 argument);
    void *stack;
    s32 stack_size;
    void *global;
    s32 first_priority, priority;
    u32 attributes, option;
    s32 wait, wait_for, wakeups;
};
extern s32 func_004358E0(struct parameters *how);                                     /* CreateThread */
extern s32 func_00435900(s32 thread, u64 argument);                                   /* StartThread */
extern s32 func_004357C0(s32 interrupt, s32 (*handler)(s32 interrupt), s32 next);     /* AddIntcHandler */
extern s32 func_00435820(s32 interrupt);                                              /* EnableIntc */
extern s32 func_004359D0(void);                                                       /* GetThreadId */
extern s32 func_00435A00(void);                                                       /* SleepThread */
extern s32 func_00435A10(s32 thread);                                                 /* WakeupThread */
extern void func_00435700(s32 result);                                                /* Exit */

static volatile s32 pictures, seen;
static s32 first_thread;

static s32 on_a_picture(s32 interrupt) { return ++pictures, interrupt * 0; }

static void looks_on(u64 argument)
{
    while (pictures < (s32)argument) /* nothing in here leaves the game, so the port has to notice that somebody waits */
        ;
    seen = pictures;
    func_00435A10(first_thread);
}

void loader_threads(s32 how_many)
{
    static char stack[0x4000] __attribute__((aligned(16)));
    struct parameters how = {.function = looks_on, .stack = stack, .stack_size = sizeof stack, .first_priority = 5};
    first_thread = func_004359D0();
    func_004357C0(3, on_a_picture, -1);
    func_00435820(3);
    func_00435900(func_004358E0(&how), (u64)how_many);
    func_00435A00(); /* until the other one wakes this one up */
    func_00435700(seen);
}
