#pragma once
// For looking at a run without a window: draws with the renderer's exact and slow way and writes what the television shows as PNG files.
#include <cstdint>
#include <filesystem>
#include <memory>

namespace ae3 {

class Pictures {
public:
    // One picture in `every` fields. Only the lists of the last fields before it are drawn; textures are always kept.
    Pictures(std::filesystem::path folder, std::uint64_t every);
    ~Pictures();

    void field();

private:

    struct Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace ae3
