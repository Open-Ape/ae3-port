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
#include <utility>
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

// Both threads that read keep the file open. To open it again, Windows waits for every read from it that is still on its way to the drive, also for those of the other thread.
void *opened(const std::filesystem::path &file, DWORD others)
{
    void *const handle = CreateFileW(file.c_str(), GENERIC_READ, others, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle == INVALID_HANDLE_VALUE ? nullptr : handle;
}

bool read_at(void *file, std::uint64_t at, std::uint32_t size, void *to) // all of it?
{
    OVERLAPPED from{};
    from.Offset = static_cast<DWORD>(at), from.OffsetHigh = static_cast<DWORD>(at >> 32);
    DWORD there = 0;
    return file && ReadFile(file, to, size, &there, &from) && there == size;
}

} // namespace

DiscImage::DiscImage(const std::filesystem::path &file) : file_(std::filesystem::absolute(file)), name_(file.string()), ahead_(file_)
{
    open();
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

void DiscImage::Closes::operator()(void *handle) const
{
    CloseHandle(handle);
}

// Nobody else can write, move or delete the file then. If somebody has it open for writing already, the game runs all the same.
void DiscImage::open()
{
    open_.reset();
    open_.reset(opened(file_, FILE_SHARE_READ));
    if (!open_)
        open_.reset(opened(file_, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE));
}

bool DiscImage::read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to)
{
    using namespace std::chrono_literals;
    constexpr int patience = 16; // tries, in 8 seconds: for a test
    constexpr std::uint32_t most = 16 * 1024; // sectors, 32 MB
    if (!count || count > most)
        return false;
    const auto there = [&] { return read_at(open_.get(), std::uint64_t{sector} * sector_size, count * sector_size, to); };
    Waiting waiting("The game waits for the drive with the image of the disc.");
    if (there())
        return true;
    if (std::uint64_t{sector} + count > sectors_) // nothing is there; also at the start, when their number is not known yet
        return false;
    // The file was there before: the drive with it was pulled out, or a network is away. If it is back already, for example after the PC has slept, it only needs a new handle.
    for (int tries = 0;; tries++) {
        open();
        if (there()) {
            if (tries)
                tell("The image of the disc is there again");
            return true;
        }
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

// A drive that is away, or that has to start first, can need long for an answer, and nobody waits for this one any more.
DiscImage::Ahead::~Ahead()
{
    {
        const std::lock_guard hold(shared_->lock);
        shared_->ends = true;
    }
    shared_->news.notify_one();
    const HANDLE thread = thread_.native_handle();
    for (int tries = 0; tries < 10; tries++) {
        CancelSynchronousIo(thread); // more than once: the read can begin a moment after it
        if (WaitForSingleObject(thread, 20) == WAIT_OBJECT_0) {
            thread_.join();
            return;
        }
    }
    thread_.detach();
}

void DiscImage::expect(std::uint32_t sector, std::uint32_t count)
{
    const std::uint64_t end = std::min<std::uint64_t>(std::uint64_t{sector} + count + further, sectors_);
    if (sector < end)
        ahead_.begin(std::uint64_t{sector} * sector_size, (end - sector) * sector_size);
}

void DiscImage::Ahead::begin(std::uint64_t at, std::uint64_t size)
{
    {
        const std::lock_guard hold(shared_->lock);
        shared_->at = at, shared_->left = size, shared_->wishes++;
    }
    shared_->news.notify_one();
}

void DiscImage::Ahead::go(std::shared_ptr<Shared> shared, std::filesystem::path name)
{
    std::vector<char> bytes(128 * sector_size); // nobody looks at them
    void *file = nullptr;
    std::unique_lock hold(shared->lock);
    while (true) {
        shared->news.wait(hold, [&] { return shared->ends || shared->left; });
        if (shared->ends)
            break;
        const std::uint64_t at = shared->at, wish = shared->wishes;
        const auto size = static_cast<std::uint32_t>(std::min<std::uint64_t>(shared->left, bytes.size()));
        shared->at += size, shared->left -= size;
        hold.unlock();
        if (!file)
            file = opened(name, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
        const bool good = read_at(file, at, size, bytes.data());
        if (!good && file)
            CloseHandle(std::exchange(file, nullptr)); // the drive is away, and needs a new one when it is back
        hold.lock();
        if (!good && shared->wishes == wish) // read() finds that out as well, and says so
            shared->left = 0;
    }
    if (file)
        CloseHandle(file);
}

std::optional<DiscImage::File> DiscImage::find(std::string_view path)
{
    File here = root_;
    while (!path.empty()) {
        const std::string_view name = path.substr(0, path.find('/'));
        path.remove_prefix(std::min(path.size(), name.size() + 1));
        if (here.size > (1u << 20)) return {};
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
            if (record[0] < 33 + record[32] || record[0] > directory.size() - o) return {};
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
        throw std::runtime_error("The image of the disc has no file " + std::string(path) + ". Make it again from your disc.");
    std::string bytes((std::size_t{file->size} + sector_size - 1) / sector_size * sector_size, '\0');
    if (!read(file->sector, static_cast<std::uint32_t>(bytes.size() / sector_size), reinterpret_cast<std::uint8_t *>(bytes.data())))
        throw std::runtime_error("Cannot read " + std::string(path) + " from the disc.");
    bytes.resize(file->size);
    return bytes;
}

} // namespace ae3
