#include "loader_part.h"

AE3_REPLACE(s32, func_00100138, (s32 a, s32))
{
    counted++;
    Shared<s32>::value++;
    const Ape ape;
    const Animal animal;
    switch (a) {
    case 1: return of_the_second(ape);
    case 2: return of_the_second(animal);
    case 3: return next_number();
    default: return which_one();
    }
}
