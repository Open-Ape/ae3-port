#pragma once
// For tests: another program steers. It has started this one with "--input -", and both speak through standard input and output. In each field the game
// waits until the answer is complete, so the same answers give the same run.
//
//     to it:    steered by <number of this process>          once, at the start: the other may read the game's memory with it
//               field <n>                                    now it is asked for
//     from it:  bytes <address> <bytes in hexadecimal>       written into the game's memory
//               end                                          the game is stopped at the next field, as with --fields
//               pads <12 digits, or -> <12 digits, or ->     the pads of this field as in a recording (world.h), - for one that is not connected.
//                                                            This line ends the answer
//
// With --record the file has everything, and repeats the run without the other program.
#include "second_processor.h"

#include <cstdint>
#include <functional>
#include <string>

namespace ae3 {

class Steering {
public:
    Steering();
    struct Answer {
        Pad pads[2];
        bool end = false;
    };
    // std::runtime_error if the other program has ended or says something else
    Answer ask(std::uint64_t field, const std::function<void(std::uint32_t address, const std::string &bytes)> &write);

private:
    std::string next_line();
    std::string waiting_; // what has come and was not used yet
};

Pad pad_from(const std::string &text);   // 12 digits, or -
std::string bytes_from(const std::string &hexadecimal);
std::string bytes_of(const Pad &pad);

} // namespace ae3
