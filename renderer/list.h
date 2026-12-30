// Walks a drawing list as DMA channel 1 does and runs its commands as VIF1 does: unpacks data for VU1, starts VU1's
// programs and passes packets for the GS on.
#pragma once

#include "buffer.h"
#include "packets.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace renderer {

// The programs that the list starts. A program works on List::vu1_data() and hands its packets to Packets::feed with
// Path::program at the moment it sends them.
class Vu1 {
public:
    virtual ~Vu1() = default;
    // `address` in bytes; `top` and `itop` in quadwords, what XTOP and XITOP give.
    virtual void start(std::uint32_t address, std::uint32_t top, std::uint32_t itop) = 0;
    virtual void resume(std::uint32_t top, std::uint32_t itop) = 0; // from where the last program ended
    virtual void upload(std::uint32_t address, std::span<const std::uint8_t> code) = 0; // never past the end
};

// The registers of DMA channel 1 at the start of a list.
struct Kick {
    std::uint32_t chcr = 0, madr = 0, qwc = 0, tadr = 0, asr0 = 0, asr1 = 0;
};

// VIF1's registers that one list leaves to the next. Addresses count in quadwords.
struct VifRegisters {
    std::uint8_t cycle_length = 1, write_length = 1; // CL, WL
    std::uint8_t mode = 0;
    std::uint32_t mask = 0;
    std::array<std::uint32_t, 4> row{}, column{};
    std::uint16_t base = 0, offset = 0;
    std::uint16_t top = 0, next_top = 0;   // TOP, TOPS
    std::uint16_t itop = 0, next_itop = 0; // ITOP, ITOPS
    bool second_buffer = false;            // DBF
    std::uint16_t mark = 0;
};

class List;
struct ListData;
// Optional information carried alongside the copy, never into VIF or LookAhead.
struct ListNotes {
    virtual ~ListNotes() = default;
    virtual void begin(List&, const ListData&, Vu1&, Packets&) = 0;
    virtual void end() = 0;
};

// A drawing that borrows the current camera and material. Its commands are
// never included in the original DMA byte count, VIF stream or LookAhead.
struct Scenery {
    virtual ~Scenery() = default;
    std::size_t offset = 0;
    virtual void draw(List&, Vu1&, Packets&) const = 0;
};

// What a list has read from the memory, in one piece: its commands and data without the tags. A copy, so the memory may change
// as soon as List::collect has returned.
struct ListData {
    Buffer<std::uint8_t> stream;
    std::uint64_t bytes = 0; // that DMA has read for it, tags included
    std::shared_ptr<ListNotes> notes{};
    std::vector<std::shared_ptr<const Scenery>> scenery;
};

// What a list tells the processor, found without running it: the look at a list takes a few percent of the time that running it does.
// Keep one object for all lists of a List, in their order: a list goes on with the lengths and the open tag of the last one.
class LookAhead {
public:
    struct Message { // a packet wrote one of the three registers that the processor reads: SIGNAL, FINISH, LABEL
        std::uint32_t number;
        std::uint64_t value;
    };
    struct Found {
        std::vector<std::uint32_t> noticed; // what List::run returns
        std::vector<Message> messages;      // of the list's own packets, in their order. Those of a vector program are not seen
    };
    // Throws std::runtime_error, as List::run would, on a command that is none and on a list that ends inside a command.
    [[nodiscard]] Found list(const ListData& data);
    [[nodiscard]] Found packets(std::span<const std::uint8_t> data); // of DMA channel 2, or written by the processor

    std::uint8_t cycle_length = 1, write_length = 1;

private:
    void feed(std::span<const std::uint8_t> data, Found& found);
    struct Tag {
        std::uint32_t left = 0;
        std::uint64_t names = 0;
        std::uint8_t format = 0, name_count = 1, next = 0;
    } tag_;
};

class List {
public:
    static constexpr std::size_t vu1_data_size = 16 * 1024;

    // Runs a list to its end. The spans are main memory and the scratchpad; both sizes must be powers of two.
    // Returns the commands that the processor can notice, in their order: those that asked for an interrupt (bit 31), and each MARK,
    // whose number the processor finds when the next interrupt comes. Throws std::runtime_error on anything a list cannot contain.
    // Then Packets::drop() has been called, and the registers are as the list has left them: the next list can run.
    std::vector<std::uint32_t> run(const Kick& kick, std::span<const std::uint8_t> memory,
                                   std::span<const std::uint8_t> scratchpad, Vu1& vu1, Packets& packets);

    // A list for DMA channel 2 has packets for the GS and no commands.
    void run_packets(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad,
                     Packets& packets);

    // What a list reads, tags included, in the order of reading. For recordings.
    struct Place {
        bool in_scratchpad;
        std::uint32_t offset; // both memories wrap around: a place can go on at 0
        std::size_t size;
    };
    // Copies what a list reads into `to`, which can be used again and again. `allowed` is asked before a place is read; without it
    // every place is. Throws std::runtime_error on a chain that is none.
    using Allowed = bool (*)(const Place& place);
    // Only for the thread that collects. Called for payloads in main memory, after the bytes have been copied.
    using Note = void (*)(ListData&, std::uint32_t address, std::size_t size);
    static thread_local Note note;
    using Returned = void (*)(ListData&, std::uint32_t next);
    static thread_local Returned returned;
    // Optional extra model packets are drawn normally but add no bus time.
    static thread_local bool (*extra_packet)(std::uint32_t address);
    static void collect(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad, ListData& to,
                        Allowed allowed = nullptr);
    static void collect_packets(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad, ListData& to,
                                Allowed allowed = nullptr); // of a list for DMA channel 2
    // The second half of run() and run_packets(): needs no memory of the game any more.
    std::vector<std::uint32_t> run(const ListData& data, Vu1& vu1, Packets& packets);
    void run_packets(const ListData& data, Packets& packets);

    [[nodiscard]] static std::vector<Place> places(const Kick& kick, std::span<const std::uint8_t> memory,
                                                   std::span<const std::uint8_t> scratchpad);

    [[nodiscard]] std::span<std::uint8_t> vu1_data() { return data_; }
    VifRegisters vif;
    float share = 1; // private poses use the same fraction as the camera

private:
    std::size_t command(std::uint32_t code, std::size_t position, std::span<const std::uint8_t> stream, Vu1&, Packets&);
    std::size_t unpack(std::uint32_t code, std::size_t position, std::span<const std::uint8_t> stream);
    void next_buffer();

    alignas(16) std::array<std::uint8_t, vu1_data_size> data_{}; // the programs load whole quadwords
    ListData own_; // of run() with a Kick; kept to reuse the storage
};

} // namespace renderer
