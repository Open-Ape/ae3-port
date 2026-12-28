// The disc drive. There is one, and two services read from it: Disc for the main processor's library and FILE3 for the
// game's archive. In the original both go through CDVDMAN, which refuses a command while another one is under way. What
// a refused caller does then is its own affair and is in disc.cpp and file3_streams.cpp.
#pragma once

#include "service.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace services {

class Drive {
public:
    // What sceCdGetError tells. There is one number for everybody: a command that starts clears it, and one that ends
    // sets it, whoever gave the command.
    enum Error : std::uint32_t { no_error = 0, read_error = 0x30, read_failed = 253, not_started = 254 };

    static constexpr std::uint32_t block_sectors = 16; // CDVDMAN moves no more than this at once

    explicit Drive(Board& board) : board_(board) {}

    [[nodiscard]] bool busy() const { return busy_; }
    [[nodiscard]] std::uint32_t head() const { return head_; } // the sector behind the last one read
    [[nodiscard]] std::uint32_t error() const { return error_; }
    void set_error(std::uint32_t error) { error_ = error; }

    // sceCdMmode: reads of another kind of disc are refused, for everybody.
    void set_media(std::uint32_t media);
    [[nodiscard]] bool ready_to_read() const;

    // Commands, only for a drive that is not busy. `ended` is called when the drive is free again and may give the next
    // command at once; whoever else waits looks after that.
    using Ended = std::function<void(bool good)>;
    // `sector` counts from the first one of the read.
    using Arrived = std::function<void(std::uint32_t sector, View data)>;
    struct Read {
        std::uint32_t first = 0, count = 0;
        std::uint32_t block = block_sectors;       // how much is handed over at once
        std::uint32_t first_block = block_sectors; // the same for the first time
        bool quick = false; // a single FILE3 block that is ready at the next cycle
    };
    void read(Read read, Arrived arrived, Ended ended);
    void move(std::uint64_t time, std::uint32_t to, std::function<void()> ended);
    void stop(std::uint64_t time, std::function<void()> ended); // the motor, until the next command
    [[nodiscard]] bool stopped() const { return stopped_; }

    // sceCdInit: its mode 5 takes the drive's interrupts away, any other gives them back.
    void set_usable(bool usable) { usable_ = usable; }

    // sceCdGetReadPos: how much of the read had arrived before the latest block, in bytes.
    [[nodiscard]] std::uint32_t read_position() const;

    // Calls `then` now if the drive is free, or else when somebody who waits finds it free, in the order of asking.
    void when_idle(std::function<void()> then);
    // Calls `then` once, when a command has ended or another kind of disc is allowed.
    void when_changed(std::function<void()> then) { waiting_.push_back(std::move(then)); }

    // Forgets the command and everybody who waits. The head stays where it is.
    void restart();

private:
    void begin();
    void next_block(Read read, std::uint32_t done, std::uint32_t size, Arrived arrived, Ended ended);
    void end(bool good, const Ended& ended);
    void wake_waiting();
    void after(std::uint64_t time, std::function<void()> what); // nothing after a restart

    static constexpr std::uint32_t media_dvd = 2, media_any = 255;

    Board& board_;
    std::uint32_t head_ = 0;
    std::uint32_t error_ = no_error;
    std::uint32_t media_ = media_any;
    bool busy_ = false, stopped_ = false, usable_ = true;
    std::vector<std::function<void()>> waiting_;
    std::uint32_t life_ = 0; // counts the restarts

    // For read_position().
    Read current_; // no sectors: not a read
    std::uint64_t began_ = 0;
    std::uint32_t head_before_ = 0;
};

} // namespace services
