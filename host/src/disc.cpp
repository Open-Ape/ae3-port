#include "openape/disc.hpp"

#include <chrono>
#include <fstream>
#include <limits>

namespace openape {
namespace {

constexpr std::uint32_t sector_size = 2048;
constexpr std::uint32_t max_transfer = 32 * 1024 * 1024;

ReadResult read_exact(const std::filesystem::path& file, std::uint64_t offset, std::uint32_t bytes) {
    std::ifstream input(file, std::ios::binary);
    if (!input.seekg(static_cast<std::streamoff>(offset))) return {Status::io_error};
    ReadResult result{Status::ok};
    result.data.resize(bytes);
    if (!input.read(reinterpret_cast<char*>(result.data.data()), bytes))
        return {input.eof() && !input.bad() ? Status::short_read : Status::io_error};
    return result;
}

} // namespace

DiscFile::DiscFile(const std::filesystem::path& file) : file_(std::filesystem::absolute(file)) {}

Status DiscFile::read(std::uint64_t offset, std::uint32_t bytes) {
    if (request_.valid()) return Status::busy;
    constexpr auto limit = static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max());
    if (!bytes || bytes > max_transfer || offset > limit - bytes) return Status::invalid;
    try {
        request_ = std::async(std::launch::async, read_exact, file_, offset, bytes);
    } catch (const std::system_error&) {
        return Status::io_error;
    }
    return Status::pending;
}

Status DiscFile::read_sectors(std::uint32_t lsn, std::uint32_t sectors) {
    if (request_.valid()) return Status::busy;
    if (sectors > max_transfer / sector_size) return Status::invalid;
    return read(std::uint64_t{lsn} * sector_size, sectors * sector_size);
}

ReadResult DiscFile::poll() {
    if (!request_.valid()) return {Status::idle};
    if (request_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return {Status::pending};
    return wait();
}

ReadResult DiscFile::wait() {
    if (!request_.valid()) return {Status::idle};
    return request_.get();
}

} // namespace openape
