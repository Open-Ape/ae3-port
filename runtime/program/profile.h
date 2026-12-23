#pragma once
// Where the time of this PC goes: looks once in a millisecond at what the game's thread is doing, and writes a table of places at the end. For
// looking for slow functions; the game itself runs a little slower meanwhile.
#include "image.h"

#include <cstdint>
#include <filesystem>

namespace ae3 {

class Profile {
public:
    Profile(std::filesystem::path file, const GameMap &map, std::uint64_t from_field); // of the thread that calls
    ~Profile();

private:
    struct Parts;
    Parts *parts_;
};

} // namespace ae3
