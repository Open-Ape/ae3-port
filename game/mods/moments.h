/* What moments.c and the port (runtime/mods/code.cpp) agree on: whom to call for each moment that a mod can ask for with AE3_ON. For C and C++. */
#ifndef AE3_MOMENTS_H
#define AE3_MOMENTS_H

/* In the words of AE3_ON: a mod that wants to know of `step` has a function ae3_on_step. ae3_mod.h says when each of them comes. */
#define AE3_EACH_MOMENT(is) is(start) is(step) is(input) is(area) is(before_picture) is(after_picture) is(loaded) is(saved)
#define AE3_MOMENT_NUMBER(name) ae3_moment_##name,

enum {
    AE3_EACH_MOMENT(AE3_MOMENT_NUMBER)
    ae3_moment_constructors, /* not for AE3_ON: the global objects of mods in C++ get made */
    ae3_moments_in_all
};

/* The port fills the lists when it has loaded the mods, before anything of the game runs. Until then nobody wants to know anything. */
struct ae3_moment_table {
    int count[ae3_moments_in_all];      /* how many functions are called */
    unsigned calls[ae3_moments_in_all]; /* where their addresses stand, each in 4 bytes, in the order of the calls */
};

#endif
