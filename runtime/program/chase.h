#pragma once
// For tests without a player: steers from one place in the game's memory to another, for example from the player to a monkey, and presses a button
// when it is near. A line of an --input file starts it:
//     <field> chase <address of the own position> <address of the other> <distance> <button, a bit of Pad::buttons in hexadecimal; 0: the right
//     stick in the same direction, which swings the net>
// A position is three floats, x y z. The next ordinary line ends it. Which way the stick leads depends on the camera, so it is learned from what the
// stick did: first forwards, then to the right, and from then on all the time.
#include "memory.h"
#include "second_processor.h"

#include <cstdint>

namespace ae3 {

class Chase {
public:
    Chase(Address own, Address other, float distance, std::uint16_t button) : own_(own), other_(other), near_(distance), button_(button) {}
    Pad next(); // once in each field

private:
    Address own_, other_;
    float near_;
    std::uint16_t button_;
    int fields_ = 0, since_press_ = 1000;
    float x_ = 0, z_ = 0;           // the last own position
    float stick_ = 0;               // where the stick pointed: 0 forwards, to the right positive
    bool pushed_ = false;
    float ahead_x_ = 0, ahead_z_ = 1; // where forwards leads
    float turn_ = 1;                // 1 or -1: which way round
};

} // namespace ae3
