#pragma once
// The player's disc image: sectors, and the files in its directories (ISO 9660).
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

namespace ae3 {

class DiscImage {
public:
    static constexpr std::uint32_t sector_size = 2048;

    explicit DiscImage(const std::filesystem::path &file); // std::runtime_error with a sentence if it is not one
    DiscImage(const DiscImage &) = delete;
    DiscImage &operator=(const DiscImage &) = delete;

    std::uint32_t sectors() const { return sectors_; }
    bool read(std::uint32_t sector, std::uint32_t count, std::uint8_t *to); // false behind its end; std::runtime_error when the file is gone
    // read() will soon be asked for these. A hard disk needs longer to get to them than a field lasts, and a field that waits for it is late. So another thread reads them
    // now, and Windows still has them in memory then. What read() says does not depend on it.
    // Films and music are read in small pieces, each soon after the one before it. So it goes on behind them until somebody asks for something else.
    void expect(std::uint32_t sector, std::uint32_t count);
    static constexpr std::uint32_t further = 512; // sectors, a megabyte

    // For a player's game. When the file is gone, read() does not throw but asks for it twice a second until it is back: with its disc taken out, the console waits
    // as well, on both sides (001D8BCC, services/README.md). `given_up` ends the waiting with an exception: the player has closed the window.
    void wait_until_it_is_back(std::function<bool()> given_up) { given_up_ = std::move(given_up); }

    struct File {
        std::uint32_t sector, size;
    };
    std::optional<File> find(std::string_view path); // like DATA/DATA.BIN
    std::string read_file(std::string_view path);

private:
    class Ahead {
    public:
        explicit Ahead(const std::filesystem::path &file) : shared_(std::make_shared<Shared>()), thread_(go, shared_, file) {}
        ~Ahead(); // within a fifth of a second
        void begin(std::uint64_t at, std::uint64_t size); // what was wanted before is there already, or nobody wants it any more

    private:
        struct Shared { // the thread can need longer than this object is there: some drivers do not take back a read that is on its way
            std::mutex lock;
            std::condition_variable news;
            std::uint64_t at = 0, left = 0; // what is still to be read
            std::uint64_t wishes = 0; // so many up to now
            bool ends = false;
        };
        static void go(std::shared_ptr<Shared> shared, std::filesystem::path file);

        const std::shared_ptr<Shared> shared_;
        std::thread thread_;
    };
    void open();

    std::filesystem::path file_;
    struct Closes {
        void operator()(void *handle) const;
    };
    std::unique_ptr<void, Closes> open_; // its handle
    std::function<bool()> given_up_;
    std::string name_;
    std::uint32_t sectors_ = 0;
    File root_{};
    Ahead ahead_;
};

} // namespace ae3
