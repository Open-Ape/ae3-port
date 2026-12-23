// The disc as the main processor's library sees it: start, state, clock, search for a file, reads into both memories.
// What CDVDFSV answers, with as much of CDVDMAN below it as shows from outside.
#pragma once

#include "drive.h"
#include "service.h"

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace services {

// The two tables that CDVDMAN keeps of the disc's file system: its directories and the files of one of them. Kept as
// the original keeps them, byte for byte, because a found entry goes out with what earlier entries left behind in it.
class DiscCatalog {
public:
    static constexpr std::size_t entry_size = 36; // sceCdlFILE: sector, size, name[16], date[8], flags

    static constexpr std::uint32_t volume_sector = 16;
    static constexpr std::uint32_t directories_sector = 257; // on a DVD CDVDMAN takes this for granted
    static constexpr int no_directory = -1;

    [[nodiscard]] bool has_volume() const { return has_volume_; }
    void forget_files() { current_ = 0; }

    [[nodiscard]] static bool is_volume(View sector);
    void set_directories(View sector);
    void set_files(int directory, View sector);

    // Where a path leads: the number of its directory and what is left for the name of the file.
    struct Place {
        int directory = no_directory;
        std::string name;
    };
    [[nodiscard]] Place locate(const std::string& path) const;

    [[nodiscard]] bool has_files_of(int directory) const { return directory == current_; }
    [[nodiscard]] std::uint32_t sector_of(int directory) const;
    [[nodiscard]] View find(const std::string& name) const; // entry_size bytes, or nothing

private:
    static constexpr std::size_t directory_limit = 128, directory_size = 44;
    static constexpr std::size_t file_limit = 64;
    static constexpr std::size_t longest_name = 256; // the last entry's name may run over its end

    [[nodiscard]] int child(int parent, const std::string& name) const;

    bool has_volume_ = false;
    int current_ = 0; // directory whose files are in the table; they are numbered from 1
    std::array<std::uint8_t, directory_limit * directory_size + longest_name> directories_{};
    std::array<std::uint8_t, file_limit * entry_size + longest_name> files_{};
};

class Disc final : public Service {
public:
    enum Server : std::uint32_t {
        start_server = 0x80000592,
        control_server = 0x80000593, // "S commands"
        drive_server = 0x80000595,   // "N commands"
        search_server = 0x80000597,
        ready_server_old = 0x8000059A,
        ready_server = 0x8000059C
    };

    Disc(Board& board, Drive& drive);
    [[nodiscard]] std::vector<std::uint32_t> servers() const override;
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size,
              std::uint32_t number) override;

private:
    // Memory that CDVDFSV has for one service: calls arrive in one buffer, answers leave from the other. Neither is
    // ever cleared, so both show what was there before.
    struct Desk {
        Desk(std::size_t request_size, std::size_t reply_size) : request(request_size), reply(reply_size) {}
        Bytes request, reply;
    };
    struct Call {
        std::uint32_t server, function;
        Bytes sent;
        std::uint32_t answer_size, number;
        Desk* desk;
    };
    // CDVDFSV has three threads. Each does its calls one after the other; calls of different threads overtake each
    // other.
    struct Thread {
        std::deque<Call> calls;
        bool working = false;
    };
    struct MainRead;   // one sceCdRead
    struct SecondRead; // one sceCdReadIOPm
    using Then = Drive::Ended;

    [[nodiscard]] Thread& thread_of(std::uint32_t server);
    [[nodiscard]] Desk& desk_of(std::uint32_t server);
    void work(Thread& thread);
    void run(const Call& call);
    void finish(const Call& call);

    void start(const Call& call);
    void control(const Call& call);
    void move_drive(const Call& call);
    void read_clock(Desk& desk);
    void wait_until_ready(const Call& call);

    void read_to_main(const Call& call);
    void read_edge(const std::shared_ptr<MainRead>& read, std::size_t place, std::uint32_t size, Then then);
    void read_body(const std::shared_ptr<MainRead>& read);
    void read_part(const std::shared_ptr<MainRead>& read);
    void send_block(MainRead& read, std::uint32_t index, View block);
    void end_block(MainRead& read, std::uint32_t sectors);
    void try_again(const std::shared_ptr<MainRead>& read, std::uint32_t dummy);
    void read_tail(const std::shared_ptr<MainRead>& read);
    void end_read(MainRead& read);

    void read_to_second(const Call& call);
    void report_position(const std::shared_ptr<SecondRead>& read);
    void report_other_read(const Call& call);

    void search(const Call& call);
    [[nodiscard]] bool may_search();
    void load_volume(Then then);
    void load_files(int directory, Then then);
    void end_search(const Call& call, std::uint32_t result, View entry);

    void send_word(std::uint32_t address, std::uint32_t value);

    Board& board_;
    Drive& drive_;
    DiscCatalog catalog_;

    Desk start_desk_{16, 16}, control_desk_{1040, 64}, drive_desk_{1024, 64};
    Desk search_desk_{304, 16}, ready_desk_{24, 16};
    Thread control_thread_, ready_thread_, drive_thread_;

    std::uint32_t progress_ = 0;
    std::array<std::uint8_t, 144> edges_{}; // goes to the main processor's read interrupt
};

} // namespace services
