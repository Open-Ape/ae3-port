#pragma once

#include "openape/io.hpp"

#include <filesystem>
#include <future>

namespace openape {

// A read-only host file chosen by the caller. One outstanding command per
// instance. Submit, poll and wait on the same thread. Destruction joins the IO.
class DiscFile {
public:
    explicit DiscFile(const std::filesystem::path& file);
    [[nodiscard]] Status read(std::uint64_t offset, std::uint32_t bytes);
    [[nodiscard]] Status read_sectors(std::uint32_t lsn, std::uint32_t sectors);
    [[nodiscard]] ReadResult poll();
    [[nodiscard]] ReadResult wait();

private:
    std::filesystem::path file_;
    std::future<ReadResult> request_;
};

} // namespace openape
