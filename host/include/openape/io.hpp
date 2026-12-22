#pragma once

#include <cstdint>
#include <vector>

namespace openape {

enum class Status { ok, idle, pending, busy, invalid, not_found, no_space, short_read, io_error };

struct ReadResult {
    Status status;
    std::vector<std::uint8_t> data{};
};

} // namespace openape
