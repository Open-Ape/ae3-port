/* What two files of one mod share, as makers in C++ do it: each of them brings all of this along, and one of each has to stay */
#include "ae3_mod.h"

inline s32 counted = 40;
template <class type> struct Shared { static inline type value = 7; };
struct Animal {
    virtual s32 legs() const { return 4; }
    virtual s32 arms() const { return legs() - 2; }
};
struct Ape : Animal {
    s32 legs() const override { return 2; }
};
inline s32 next_number()
{
    static s32 number = 100;
    return number++;
}
__attribute__((weak)) s32 which_one() { return 1; }
s32 of_the_second(const Animal &animal);
