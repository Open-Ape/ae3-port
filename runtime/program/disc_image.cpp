#include "disc_image.h"

#include "log.h"
#include "waiting.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>

namespace ae3 {
namespace {

constexpr std::uint32_t first_descriptor = 16; // sector
constexpr std::size_t root_record = 156, size_of_disc = 80;

std::uint32_t number(const std::uint8_t *from) // the first half of a number that is there in both byte orders
{
    std::uint32_t value;
    std::memcpy(&value, from, 4);
    return value;
}

bool same_name(std::string_view a, std::string_view b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::toupper(x) == std::toupper(y); });
}

} // namespace

DiscImage::DiscImage(const std::filesystem::path &file) : disc_(file), file_(std::filesystem::absolute(file)), name_(file.string())
{
    hold();
    std::vector<std::uint8_t> sector(sector_size);
    if (!read(first_descriptor, 1, sector.data()) || std::memcmp(sector.data(), "\x01" "CD001", 6) != 0)
        throw std::runtime_error(name_ + " is not the image of a disc (an ISO file).");
    sectors_ = number(sector.data() + size_of_disc);
    std::error_code problem;
    const std::uint64_t whole = std::uint64_t{sectors_} * sector_size, there = std::filesystem::file_size(file, problem);
    if (!problem && there < whole) // it would run until the game needs something from the end
        throw std::runtime_error(name_ + " is not complete: it has " + std::to_string(there >> 20) + " MB of " + std::to_string(whole >> 20) +
                                 ". The image has to be made again from the disc.");
    root_ = {number(sector.data() + root_record + 2), number(sector.data() + root_record + 10)};
}

DiscImage::~DiscImage()
{
    if (held_)
        CloseHandle(held_);
}

// The file is opened anew for each read, because a drive that was away needs a new handle. This one only keeps others from writing, moving or deleting it.
// Without it (somebody else has the file open for writing) the game runs all the same.
void DiscImage::hold()
{
    if (held_)
        CloseHandle(held_);
    held_ = CreateFileW(file_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (held_ == INVALID_HANDLE_VALUE)
        held_ = nullptr;
}

bool DiscImage::read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to)
{
    using namespace std::chrono_literals;
    constexpr int patience = 16; // tries, in 8 seconds: for a test
    Waiting waiting("The game waits for the drive with the image of the disc.");
    for (int tries = 0;; tries++) {
        openape::ReadResult result{disc_.read_sectors(sector, count)};
        if (result.status == openape::Status::pending)
            result = disc_.wait();
        else if (result.status != openape::Status::io_error) // not a possible read
            return false;
        if (result.status == openape::Status::ok) {
            std::copy(result.data.begin(), result.data.end(), to);
            if (tries) {
                tell("The image of the disc is there again");
                hold();
            }
            return true;
        }
        if (std::uint64_t{sector} + count > sectors_) // nothing is there; also at the start, when their number is not known yet
            return false;
        // The file was there before: the drive with it was pulled out, or a network is away.
        if (!given_up_ && tries == patience)
            throw std::runtime_error("The image of the disc cannot be read any more: " + name_ + ".");
        if (given_up_ && given_up_())
            throw std::runtime_error("the window has been closed");
        if (tries == 0)
            tell("The image of the disc cannot be read. The game waits until it is there again: %s", name_.c_str());
        waiting.say("The image of the disc cannot be read:\n" + name_ + "\n\nThe game goes on as soon as it is there again.");
        std::this_thread::sleep_for(500ms);
    }
}

std::optional<DiscImage::File> DiscImage::find(std::string_view path)
{
    File here = root_;
    while (!path.empty()) {
        const std::string_view name = path.substr(0, path.find('/'));
        path.remove_prefix(std::min(path.size(), name.size() + 1));
        std::vector<std::uint8_t> directory((here.size + sector_size - 1) / sector_size * sector_size);
        if (directory.empty() || !read(here.sector, static_cast<std::uint32_t>(directory.size() / sector_size), directory.data()))
            return {};
        bool found = false;
        for (std::size_t o = 0; o + 33 < directory.size() && !found;) {
            const std::uint8_t *record = directory.data() + o;
            if (!record[0]) { // no record goes across the end of a sector
                o = (o / sector_size + 1) * sector_size;
                continue;
            }
            std::string_view entry(reinterpret_cast<const char *>(record) + 33, record[32]);
            entry = entry.substr(0, entry.find(';')); // the version of the file
            if (same_name(entry, name)) {
                here = {number(record + 2), number(record + 10)};
                found = true;
            }
            o += record[0];
        }
        if (!found)
            return {};
    }
    return here;
}

std::string DiscImage::read_file(std::string_view path)
{
    const auto file = find(path);
    if (!file)
        throw std::runtime_error("The disc has no file " + std::string(path) + ". It has to be the American version of Ape Escape 3.");
    std::string bytes((std::size_t{file->size} + sector_size - 1) / sector_size * sector_size, '\0');
    if (!read(file->sector, static_cast<std::uint32_t>(bytes.size() / sector_size), reinterpret_cast<std::uint8_t *>(bytes.data())))
        throw std::runtime_error("Cannot read " + std::string(path) + " from the disc.");
    bytes.resize(file->size);
    return bytes;
}

} // namespace ae3
