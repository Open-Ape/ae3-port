// VU1's programs as C++: runs game/vu for the programs that a list uploads and starts.
#pragma once

#include "list.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace renderer {

// Knows the game's three programs by a sum of their code. Code that is not one of them, a start address where no program
// begins, and data that a program cannot work with throw std::runtime_error; VU1's data memory is then half done.
class VectorPrograms final : public Vu1 {
public:
    static constexpr std::size_t code_size = 16 * 1024;

    // `code` is what the program memory holds at the start, at most code_size bytes. `data` is List::vu1_data().
    VectorPrograms(std::span<const std::uint8_t> code, std::span<std::uint8_t> data, Packets& packets, bool jacket = false);
    ~VectorPrograms() override;
    VectorPrograms(const VectorPrograms&) = delete;
    VectorPrograms& operator=(const VectorPrograms&) = delete;

    void start(std::uint32_t address, std::uint32_t top, std::uint32_t itop) override;
    void resume(std::uint32_t top, std::uint32_t itop) override;
    void upload(std::uint32_t address, std::span<const std::uint8_t> code) override;

    // Only to start in the middle of the game: VU1's registers VF0 to VF31. The movie program keeps its constants there
    // from one start to the next.
    void restore(std::span<const std::array<std::uint32_t, 4>, 32> registers);
    VectorPrograms(const VectorPrograms& from, std::span<std::uint8_t> data, Packets& packets);
    void moved(bool yes) { moved_ = yes; } // for a picture between two steps, see vu::Output

private:
    struct State; // the types of game/vu stay out of this header
    std::vector<std::uint8_t> code_;
    std::span<std::uint8_t> data_;
    Packets& packets_;
    std::unique_ptr<State> state_;
    bool moved_ = false;
};

} // namespace renderer
