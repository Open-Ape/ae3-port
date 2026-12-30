// The service 0x80000400: memory cards, as Sony's MCSERV and MCMAN do it. The card itself is a folder of the computer
// (card_folder.h).
#pragma once

#include "card_folder.h"
#include "service.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace services {

// What the library gets back below zero.
namespace card_error {
inline constexpr std::int32_t changed = -1,      // a formatted card that was not there before
                              not_formatted = -2, full = -3, no_entry = -4, denied = -5, not_empty = -6, no_handle = -7,
                              no_card = -11,     // from the information
                              not_ready = -12,   // from everything else
                              not_deleted = -43, // opening could not remove the old file
                              not_written = -57, // the computer refused to write the folder
                              bad_priority = -403;
}

class Cards final : public Service {
public:
    static constexpr std::uint32_t server = 0x80000400;

    explicit Cards(Board& board);

    [[nodiscard]] std::vector<std::uint32_t> servers() const override { return {server}; }
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size,
            std::uint32_t number) override;

private:
    static constexpr int ports = 2, handles = 3;

    struct Card {
        bool ready = false;         // the console has a card here that it knows
        std::int32_t formatted = 0; // 1, or the error -2, or 0: has to be looked at again
        std::string folder;         // of the card that was looked at last
        std::uint64_t asked = 0;    // when the last information about it was asked for
        std::uint64_t not_before = 0; // when a folder that could not be read is looked at again
        std::string problem;        // the last one that the log has
        CardFolder files;
        CardPlace current;          // the current directory
    };
    struct Handle {
        bool used = false, may_write = false, may_read = false;
        bool changed = false; // written to, and the entry does not say so yet
        int port = 0, slot = 0;
        std::int32_t position = 0, size = 0;
        int content = -1;
        CardPlace place;     // the file's entry
        CardPlace directory; // the entry of the directory it is in
        CardPlace previous_place;
        CardEntry previous; // the last complete file, until close or a successful flush
        CardContent previous_content;
    };
    struct Found { // where a name was looked for
        CardPlace place;
        int free = -1; // the first free entry; looked for only if it is not negative at the start
        std::string host; // the name in the computer's folder of the file that is being replaced
    };
    struct Request {
        std::uint32_t function;
        Bytes sent;
        std::uint32_t answer_size, number;
    };
    struct Copy {
        std::uint32_t address;
        Bytes data;
    };

    // The queue: the service works on one call at a time.
    void start();
    void finish();
    [[nodiscard]] std::int32_t run(std::uint32_t function);
    [[nodiscard]] std::int32_t field(std::size_t offset) const { return get<std::int32_t>(packet_, offset); }
    [[nodiscard]] std::string name_sent() const { return text(packet_, name_offset, 1024); }
    void copy(std::uint32_t address, View data) { copies_.push_back({address, Bytes(data.begin(), data.end())}); }

    // MCSERV: one for each function.
    [[nodiscard]] std::int32_t serve_information();
    [[nodiscard]] std::int32_t serve_read();
    [[nodiscard]] std::int32_t serve_write();
    [[nodiscard]] std::int32_t serve_list();
    [[nodiscard]] std::int32_t serve_change_directory();
    [[nodiscard]] std::int32_t serve_set_information();

    // MCMAN.
    [[nodiscard]] std::string folder_of(int port, int slot); // of the card that is in this slot now, or nothing
    [[nodiscard]] std::int32_t look_at(int port, int slot);  // finds a new card
    [[nodiscard]] std::int32_t check(int port, int slot);    // only asks whether the known card is still there
    void forget(int port, int slot);
    void close_all(int port, int slot);
    [[nodiscard]] std::int32_t open(int port, int slot, const std::string& name, std::uint32_t flags);
    [[nodiscard]] std::int32_t close(int number);
    [[nodiscard]] std::int32_t flush(int number);
    [[nodiscard]] std::int32_t seek(int number, std::int32_t offset, std::int32_t origin);
    [[nodiscard]] std::int32_t read(int number, std::span<std::uint8_t> to);
    [[nodiscard]] std::int32_t write(int number, View from);
    [[nodiscard]] std::int32_t list_next(int port, int slot, std::uint32_t flags, bool count_only,
            std::span<std::uint8_t> to);
    [[nodiscard]] std::int32_t change_directory(int port, int slot, const std::string& name);
    [[nodiscard]] std::int32_t set_information(int port, int slot, const std::string& name, View information,
            std::uint32_t flags);
    [[nodiscard]] std::int32_t remove(int port, int slot, const std::string& name, std::uint32_t flags);
    [[nodiscard]] std::int32_t free_entries(int port, int slot, const std::string& name);
    [[nodiscard]] std::int32_t format(int port, int slot, bool only_erase);

    // The parts of open() and remove().
    [[nodiscard]] std::int32_t open_existing(int number, const CardEntry& entry, std::uint32_t flags);
    [[nodiscard]] std::int32_t create(int number, Found found, const std::string& name, std::uint32_t flags);
    [[nodiscard]] std::int32_t remove_entry(int port, int slot, CardPlace place);

    // Finds `name`. 0: it is there. 1: only the last part is missing, and `found` has the directory. 2: something
    // before it
    // is missing. 3: it is hidden. `entry` is set only with 0.
    [[nodiscard]] std::int32_t find(Card& card, const std::string& name, Found& found, CardEntry*& entry);
    [[nodiscard]] std::int32_t find_in(Card& card, CardEntry& directory, std::string_view name, Found* found);

    // Writes size and content into the file's entry, and the time there and in its directory.
    void update_entry(Handle& handle);
    void remember(Handle& handle, const CardEntry& entry);
    void restore(Handle& handle);
    [[nodiscard]] int grow(int port, int content, const Handle* writer);
    // Brings the folder up to date. `result`, or the error if that did not work.
    [[nodiscard]] std::int32_t save(int port, std::int32_t result);
    [[nodiscard]] Handle* handle(int number);
    [[nodiscard]] CardTime clock();

    static constexpr std::size_t name_offset = 20, inline_offset = 32;
    static constexpr std::uint32_t staging_size = 8192;

    Board& board_;
    std::array<Card, ports> cards_;
    std::array<Handle, handles> handles_;

    // The buffers of MCSERV. They keep what the calls before left in them, and some of that gets out.
    Bytes packet_, staging_;
    std::array<std::uint32_t, 3> answer_{};

    // The list that is being read: the original has one for all cards.
    int listed_ = -1;
    std::uint32_t listed_length_ = 0, list_position_ = 0;
    std::size_t pattern_offset_ = 0; // in the packet of each call, also of those that go on

    std::deque<Request> waiting_;
    bool busy_ = false;
    std::vector<Copy> copies_;
    std::uint32_t bytes_moved_ = 0; // by the call that is being done, for its time
};

} // namespace services
