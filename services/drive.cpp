#include "drive.h"

#include "timing.h"

#include <algorithm>
#include <utility>

namespace services {
namespace {

[[noreturn]] void unfinished(const std::string& what) { throw std::runtime_error("disc: " + what + " is not there"); }

} // namespace

void Drive::after(std::uint64_t time, std::function<void()> what) {
    board_.after(time, [this, life = life_, what = std::move(what)] {
        if (life == life_) what();
    });
}

void Drive::restart() {
    ++life_;
    waiting_.clear();
    current_ = {};
    error_ = no_error;
    media_ = media_any;
    busy_ = stopped_ = false;
    usable_ = true;
}

void Drive::set_media(std::uint32_t media) {
    media_ = media;
    wake_waiting();
}

bool Drive::ready_to_read() const { return !busy_ && (media_ == media_dvd || media_ == media_any); }

void Drive::begin() {
    if (!usable_) unfinished("a command for the drive after sceCdInit(5)");
    if (busy_) throw std::logic_error("disc: a command for a drive that is busy");
    busy_ = true;
    stopped_ = false;
    error_ = no_error;
    current_ = {};
}

void Drive::move(std::uint64_t time, std::uint32_t to, std::function<void()> ended) {
    begin();
    after(time, [this, to, ended = std::move(ended)] {
        head_ = to;
        end(true, [&ended](bool) { ended(); });
    });
}

void Drive::stop(std::uint64_t time, std::function<void()> ended) {
    move(time, head_, [this, ended = std::move(ended)] {
        stopped_ = true;
        ended();
    });
}

void Drive::read(Read read, Arrived arrived, Ended ended) {
    if (read.count == 0) unfinished("a read of no sectors");
    begin();
    board_.outside().disc_read_begins(read.first, read.count);
    current_ = read;
    began_ = board_.now();
    head_before_ = head_;
    next_block(read, 0, std::min(read.first_block, read.count), std::move(arrived), std::move(ended));
}

void Drive::next_block(Read read, std::uint32_t done, std::uint32_t size, Arrived arrived, Ended ended) {
    const std::uint32_t sector = read.first + done;
    after(read.quick ? 1 : board_.timing().disc_read(head_, sector, size),
          [this, read, done, size, sector, arrived = std::move(arrived), ended = std::move(ended)] {
        Bytes data(std::size_t{size} * sector_size);
        head_ = sector + size;
        if (!board_.outside().read_disc(sector, size, data.data())) return end(false, ended);
        arrived(done, data);
        if (done + size == read.count) return end(true, ended);
        next_block(read, done + size, std::min(read.block, read.count - done - size), arrived, ended);
    });
}

void Drive::end(bool good, const Ended& ended) {
    busy_ = false;
    error_ = good ? no_error : read_error;
    current_ = {};
    wake_waiting();
    ended(good);
}

// Not at once: what follows a command comes first, and that may be the next command. On the console the caller goes on
// first too: CDVDFSV keeps its thread between the parts of a read, and FILE3's thread has a higher priority than
// CDVDFSV's.
void Drive::wake_waiting() {
    for (auto& then : std::exchange(waiting_, {})) after(0, std::move(then));
}

void Drive::when_idle(std::function<void()> then) {
    if (!busy_) return then();
    when_changed([this, then = std::move(then)] { when_idle(then); });
}

// A read can be handed over as a whole. What the original would tell in the middle of it follows from the time.
std::uint32_t Drive::read_position() const {
    const std::uint64_t passed = board_.now() - began_;
    const std::uint32_t uneven = current_.first % block_sectors;
    std::uint32_t size = current_.count > 64 && uneven != 0 ? block_sectors - uneven : block_sectors;
    std::uint32_t before = 0, arrived = 0;
    while (arrived < current_.count) {
        size = std::min(size, current_.count - arrived);
        if (board_.timing().disc_read(head_before_, current_.first, arrived + size) > passed) break;
        before = arrived;
        arrived += size;
        size = block_sectors;
    }
    return before * sector_size;
}

} // namespace services
