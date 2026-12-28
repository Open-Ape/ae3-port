// FILE3, the game's own reader of DATA.BIN: opens files of the archive, reads them ahead into a common buffer and sends
// them to where the game wants them. It has no number to be called by: requests come in a ring in the second
// processor's memory, a command says that there are new ones, and every request is answered with a command. README.md
// has the protocol.
//
// The original is one thread. So is this: run() is that thread, and co_await stands where the original sleeps.
#pragma once

#include "drive.h"
#include "file3_index.h"
#include "file3_task.h"
#include "service.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace services {

class File3 final : public Service {
public:
    static constexpr std::uint32_t set_register = 0x80000001; // SIFCMD's own command: index, value

    // The software registers through which the two sides find each other.
    enum Register : std::uint32_t {
        archive_sector = 25,  // where DATA.BIN begins on the disc
        index_address = 26,   // the archive's directory in the second processor's memory
        answer_command = 27,  // the number of the command for answers
        request_command = 28, // the number of the command that announces requests
        ring_bytes = 29,
        buffer_sectors = 30, // in the answer: where the ring of requests is, or 0
        ready = 31
    };

    // The Japanese disc has an earlier module, FILE. Its "open" and "load" can do less and "open" is packed differently; what
    // else is different is in README.md.
    enum class Format { file, file3 };

    // The module's arguments mean nothing to either of them.
    File3(Board& board, Drive& drive, std::string arguments, Format format = Format::file3);

    bool command(std::uint32_t command, View packet, std::uint32_t data, std::uint32_t size) override;

private:
    // Where a file's data goes through: a part of the common buffer, filled by the drive, emptied by the game.
    struct Stream {
        std::uint16_t sectors = 0; // its part of the buffer; the parts lie in the order of the streams
        std::uint8_t id = 0;       // the handle the game gets
        std::uint8_t flags = 0;
        std::int32_t file = 0;      // its entry in the archive's directory
        std::uint32_t position = 0; // the next byte for the game
        std::uint32_t write = 0, read = 0; // sectors in its part
        std::uint32_t last_bytes = 0;      // of the last sector that the drive has filled; 0: all of it
        bool full = false;                 // write == read can mean both
        std::uint32_t client = 0, client_id = 0; // the request that waits for data; 0: none
        std::uint32_t target = 0;
        std::int32_t wanted = 0; // bytes still to deliver
        bool to_second_processor = false;
        std::uint32_t pieces = 0;          // list of what to read and what to skip, 0: read everything
        std::uint32_t pieces_position = 0; // in the file
        std::uint32_t end = 0;             // do not read further, 0: up to the end of the file

        [[nodiscard]] bool has(std::uint8_t flag) const { return (flags & flag) != 0; }
        [[nodiscard]] std::uint32_t filled() const;       // sectors
        [[nodiscard]] std::int32_t bytes_ready() const;
        void skip(std::int32_t bytes); // moves the game's place, either way
        void consume(std::int32_t bytes);
        void accept(std::int32_t bytes); // the drive has written so much
    };
    static constexpr std::uint8_t reading = 1, close_at_end = 2, in_archive = 4, paused = 8; // flags
    static constexpr std::size_t most_streams = 16;
    static constexpr std::int32_t sector_bytes = 2048;

    // What the answer to a request says, in this order. Fields keep their value from one answer to the next.
    struct Answer {
        std::uint32_t size = 0, request = 0, client = 0, client_id = 0;
        std::int32_t result = 0;
        std::uint32_t ring_free_up_to = 0;
        std::uint32_t done = 0;
        std::uint32_t status_target = 0;
    };
    struct Status { // the archive's files have only these two of the 64 bytes
        std::uint32_t mode = 0, size = 0;
    };

    // Sleeping. Each of these is awaited by the thread and woken by the board.
    struct Sleep {
        File3& file3;
        [[nodiscard]] bool await_ready() const noexcept { return false; }
        void await_suspend(std::coroutine_handle<> thread) const noexcept { file3.asleep_ = thread; }
        void await_resume() const noexcept {}
    };
    void wake();
    void wake_at(std::uint64_t cycle);
    [[nodiscard]] std::function<void()> waker(); // wakes the thread if this object is still there

    Task<void> run();
    bool set_up();
    Task<void> wait_for_requests();

    // Requests. `at` is the packet's place in the ring. handle() is false if the request has to wait for another one.
    bool handle(std::uint32_t at);
    void begin_answer(std::uint32_t at, bool done);
    void answer(std::int32_t result);
    std::int32_t open(std::uint32_t at);
    std::int32_t close(std::uint32_t at);
    std::int32_t cancel(std::uint32_t at);
    std::int32_t seek(std::uint32_t at);
    std::int32_t read(std::uint32_t at);
    std::int32_t file_number(std::uint32_t at);
    std::int32_t status(std::uint32_t at);
    std::int32_t list_directory(std::uint32_t at);
    std::int32_t load(std::uint32_t at);
    std::int32_t pause(std::uint32_t at);

    void send(std::uint32_t target = 0, View data = {}, const Status* status = nullptr);
    void send_register(Register which, std::uint32_t value);

    // Files of mods lie over those of the archive (ae3::Outside). A handle says which of both it is, and everything here asks these. Without mods
    // they are the functions of the index.
    [[nodiscard]] std::int32_t find_file(std::uint32_t path) const;
    [[nodiscard]] ArchiveIndex::Place place(std::int32_t file) const;
    [[nodiscard]] std::string file_name(std::int32_t file) const;
    struct Directory {
        std::int32_t in_archive;             // not_found: only mods have it, or nobody
        std::string path;
        std::span<const std::int32_t> added; // the files that mods have put there

        [[nodiscard]] bool is_there() const { return in_archive >= 0 || !added.empty(); }
    };
    [[nodiscard]] Directory find_directory(std::uint32_t path) const;

    // Streams (file3_streams.cpp)
    Stream* add_stream();
    void remove_stream(Stream& stream);
    Stream* find(std::uint32_t id);
    [[nodiscard]] bool has_work() const;
    Task<bool> serve_streams(); // false: nothing could be done
    Task<std::int32_t> fill(Stream& stream, std::uint32_t part, std::int32_t sectors, std::uint32_t offset);
    Task<std::int32_t> fill_pieces(Stream& stream, std::uint32_t part, std::int32_t sectors, std::uint32_t offset);
    Task<void> wait_for_drive();
    Task<std::int32_t> read_file(std::uint32_t to, ArchiveIndex::Place file, std::uint32_t offset, std::int32_t bytes, bool quick);
    void deliver(Stream& stream, std::uint32_t part, std::int32_t ready);
    void deliver_piece(const Stream& stream, std::uint32_t from, std::uint32_t target, std::uint32_t bytes);

    [[nodiscard]] std::uint32_t next_in_ring(std::uint32_t at) const;
    [[nodiscard]] std::uint32_t field(std::uint32_t at, std::uint32_t offset) const;

    Board& board_;
    Drive& drive_;
    bool earlier_; // Format::file
    std::array<std::uint32_t, 32> registers_{};
    bool listening_ = false; // the handler for announcements is there

    std::uint32_t ring_ = 0, ring_end_ = 0;
    std::uint32_t ring_write_ = 0, ring_read_ = 0;
    std::uint32_t buffer_ = 0;
    std::uint32_t used_ids_ = 0;
    std::array<Stream, most_streams> streams_{};
    std::size_t count_ = 0;
    std::optional<ArchiveIndex> index_;
    Answer answer_;

    bool woken_ = false;             // an announcement since the thread last slept
    bool waits_for_requests_ = false;
    std::coroutine_handle<> asleep_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(); // appointments look whether this object is still there
    Task<void> thread_;
};

} // namespace services
