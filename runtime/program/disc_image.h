#pragma once
// The player's disc image: sectors, and the files in its directories (ISO 9660). And what it is made of: the files of mods are read in the same way
// (files_of_mods.h).
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace ae3 {

class Waiting;

// A file of this PC that the game cannot go on without. It stays open, and one thread at a time uses it.
class NeededFile {
public:
    // `what` and `name` are for the sentences about it: "The image of the disc" cannot be read, and its name behind that. `is_let_go`: others may delete or
    // replace it while it is open, and what is read stays as it was. Otherwise nobody can write, move or delete it.
    NeededFile(const std::filesystem::path &file, std::string name, std::string what, bool is_let_go);

    bool read(std::uint64_t at, std::uint32_t size, void *to); // all of it? At most 32 MB
    // read() has failed for something that has to be there: a drive was pulled out, or a network is away. This asks for it twice a second until it is back.
    // With its disc taken out, the console waits as well. `given_up` ends the waiting with an exception: the player has closed the window. Without it, this
    // gives up after 8 seconds.
    void read_when_it_is_back(std::uint64_t at, std::uint32_t size, void *to, Waiting &waiting, const std::function<bool()> &given_up);

    struct Stamp {
        std::uint64_t size;
        std::int64_t written; // as Windows counts time
        bool operator==(const Stamp &) const = default;
    };
    std::optional<Stamp> stamp() const; // of the open file
    // From now on a file with another stamp is not this one any more. read_when_it_is_back() says so with an exception.
    void has_to_stay_as_it_is() { first_ = stamp(); }

private:
    struct Closes {
        void operator()(void *handle) const;
    };
    void open(); // again, if it is open already

    std::filesystem::path file_;
    std::string name_, what_;
    bool is_let_go_;
    std::unique_ptr<void, Closes> open_; // its handle. Null: it cannot be read now
    std::optional<Stamp> first_;
};

// Joins a thread that is about to end, but may still be in a read that nobody waits for any more. A drive that is away, or that has to start first, can need
// long for its answer, and some drivers do not take back a read that is on its way. So after a fifth of a second the thread is left alone: it may only use
// what it holds itself.
void let_end(std::thread &thread);

// The game will soon ask for something in a file. A hard disk needs longer to get there than a field lasts, and a field that waits for it is late. So another
// thread reads it now, and Windows still has it in memory then. Nothing depends on what this one finds.
class ReadAhead {
public:
    ReadAhead() : shared_(std::make_shared<Shared>()), thread_(go, shared_) {}
    ~ReadAhead(); // within a fifth of a second
    ReadAhead(const ReadAhead &) = delete;
    ReadAhead &operator=(const ReadAhead &) = delete;
    void begin(const std::filesystem::path &file, std::uint64_t at, std::uint64_t size); // what was wanted before is there already, or nobody wants it any more

private:
    struct Shared {
        std::mutex lock;
        std::condition_variable news;
        std::filesystem::path file;
        std::uint64_t at = 0, left = 0; // what is still to be read
        std::uint64_t wishes = 0;       // so many up to now
        bool ends = false;
    };
    static void go(std::shared_ptr<Shared> shared);

    const std::shared_ptr<Shared> shared_;
    std::thread thread_;
};

class DiscImage {
public:
    static constexpr std::uint32_t sector_size = 2048;

    explicit DiscImage(const std::filesystem::path &file); // std::runtime_error with a sentence if it is not one
    DiscImage(const DiscImage &) = delete;
    DiscImage &operator=(const DiscImage &) = delete;

    std::uint32_t sectors() const { return sectors_; }
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to) { return read(sector, count, to, given_up_); }
    // A check of a mod has its own time limit, even while a game reads the same disc.
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to, const std::function<bool()> &given_up);
    // read() will soon be asked for these: see ReadAhead. What read() says does not depend on it.
    // Films and music are read in small pieces, each soon after the one before it. So it goes on behind them until somebody asks for something else.
    void expect(std::uint32_t sector, std::uint32_t count);
    static constexpr std::uint32_t further = 512; // sectors, a megabyte

    // For a player's game. When the file is gone, read() does not throw but asks for it twice a second until it is back: with its disc taken out, the console waits
    // as well, on both sides (001D8BCC, services/README.md). `given_up` ends the waiting with an exception: the player has closed the window.
    void wait_until_it_is_back(std::function<bool()> given_up) { given_up_ = std::move(given_up); }
    void has_to_stay_as_it_is() { open_.has_to_stay_as_it_is(); } // as NeededFile: another file in its place is not this image

    struct File {
        std::uint32_t sector, size;
    };
    std::optional<File> find(std::string_view path); // like DATA/DATA.BIN
    std::string read_file(std::string_view path);

private:
    std::filesystem::path file_;
    std::string name_;
    NeededFile open_;
    std::function<bool()> given_up_;
    std::uint32_t sectors_ = 0;
    File root_{};
    ReadAhead ahead_;
};

} // namespace ae3
