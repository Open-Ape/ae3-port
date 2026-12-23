// The directory of a disc image (ISO 9660, ECMA-119): where a file begins and how long it is.
#pragma once

#include "second_processor.h" // runtime/

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace services {

class IsoDirectory {
public:
    struct Entry {
        std::uint32_t first = 0; // sector
        std::uint32_t size = 0;  // bytes
        bool directory = false;
        std::string name;                   // as the disc has it: "DATA.BIN;1"
    };

    explicit IsoDirectory(ae3::Outside& outside) : outside_(outside) {}

    // "\\MODULES\\FILE3.IRX;1", "modules/file3.irx", "cdrom0:\\DATA.BIN;1": all the same to it. Both slashes separate,
    // capital and small letters are equal, and a name without a version finds the first version. Nothing is kept: the
    // disc may be changed.
    [[nodiscard]] std::optional<Entry> find(std::string_view path) const;

    // All that a directory holds, without the entries for itself and the one above.
    [[nodiscard]] std::vector<Entry> list(const Entry& directory) const;
    [[nodiscard]] std::optional<Entry> root() const; // nothing if this is no ISO 9660 disc

private:
    ae3::Outside& outside_;
};

} // namespace services
