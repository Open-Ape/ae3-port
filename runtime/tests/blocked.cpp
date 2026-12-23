// A program that lies in the middle of the game's main memory itself (see CMakeLists.txt). Starting it once more cannot help, so
// it has to end with a sentence that says what is in the way.
#include "memory.h"

int main()
{
    ae3::claim_address_space();
    return 0; // not reached
}
