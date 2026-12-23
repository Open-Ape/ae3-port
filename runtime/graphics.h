#pragma once
// Where the game's drawing lists go. The DMA controller hands over a list at the moment it is started; the renderer (renderer/)
// walks it to its end. What becomes of it is up to the Backend and the programs for the second vector unit that the program gives to
// use(). Without them, nothing is drawn.
//
// The lists run on a thread of their own, one after another, while the game goes on. Before a call returns, everything that a list
// reads has been copied, and what the game can learn from it has been found in that copy. So nothing that the game sees depends on
// how far the thread is. All calls come from the game's thread.
#include <array>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace renderer {
class Backend;
class Packets;
class Vu1;
}

namespace ae3 {

struct DmaStart { // the registers of a channel when it is started
    std::uint32_t control, address, count, tag, stack[2];
};

class Graphics {
public:
    Graphics();
    ~Graphics();

    // Before the first list. The programs get the unit's data memory, and the way to the backend.
    using MakePrograms = std::function<std::unique_ptr<renderer::Vu1>(std::span<std::uint8_t> data, renderer::Packets &packets)>;
    // `at_once`: no thread, every list is drawn before its call returns, and an exception comes out of that call. So it is also before
    // use(). Otherwise backend and programs belong to the drawing thread from then on, and the caller has to call reach() in every field:
    // nothing else tells the game that a list has failed.
    void use(renderer::Backend &backend, const MakePrograms &make, bool at_once = true);

    // For whoever shows the pictures: a job behind all lists so far. Only between wait() and the next list or job may the game's thread
    // touch what the drawing thread uses. An exception of a list or job comes out of the next wait for it.
    using Ticket = std::uint64_t;
    Ticket post(std::function<void()> job);
    Ticket posted() const; // the number of the last list or job
    void wait();
    // Waits for this one and all before it, and hands over the messages that vector programs have sent until there. When the game sees
    // them depends on when this is called, so that has to be at fixed times of the console: once in every field.
    void reach(Ticket ticket);
    // Waits until everything has run, also behind exceptions, and returns the first of them: before the backend goes.
    std::exception_ptr settle() noexcept;

    // Channel 0: programs and data for the first vector unit. Channel 1: a list with commands for VIF1. Channel 2: packets for the GS.
    struct Done {
        std::uint64_t bytes;                // that the list has read, for the time that it takes
        std::vector<std::uint32_t> noticed; // the commands for VIF1 that asked for its interrupt, and each MARK, in their order
    };
    Done run_first_unit(const DmaStart &start);
    Done run_list(const DmaStart &start);
    Done run_packets(const DmaStart &start);

    // What the processor writes into the two channels without DMA, 16 bytes at a time
    void write_list(std::span<const std::uint8_t> quadword);
    void write_packets(std::span<const std::uint8_t> quadword);

    // Reading a picture back: a list asks the GS for a part of its memory, then the processor turns VIF1 round and fetches it, 16 bytes at a time.
    // Turning it round waits until everything is drawn.
    void turn(bool from_graphics);
    bool turned() const { return turned_; }
    std::size_t picture_left() const;        // bytes that wait
    void read_picture(void *to, std::size_t size);

    // Packets can write three registers of the GS that are meant for the processor. What has come since the last call; of two
    // for the same register only the last one. Those in a list's own packets are here at once, those of vector programs after reach(),
    // unless a later list has written the register.
    enum MessageRegister : std::uint32_t { signal = 0x60, finish = 0x61, label = 0x62 };
    struct Message {
        std::uint32_t number;
        std::uint64_t value;
    };
    std::vector<Message> take_messages();
    std::uint64_t lists() const { return lists_; }
    // In ticks of Windows' clock (QueryPerformanceCounter): what lists and packets have cost the game's thread so far, with the waiting
    // for a picture that is read back; and what the drawing thread has spent with them, without the jobs of post(). At once, the first
    // has the second in it.
    std::int64_t time() const { return time_; }
    std::int64_t drawing_time() const;

    // The first vector unit: its memory for programs, as the game has filled it. Its functions are part of the game image.
    std::span<const std::uint8_t> first_unit_code() const;

private:
    struct Parts;
    struct Work;
    std::unique_ptr<Parts> parts_;
    std::array<std::optional<std::uint64_t>, 3> messages_; // for the processor: SIGNAL, FINISH, LABEL
    std::uint64_t lists_ = 0;
    std::int64_t time_ = 0;
    bool turned_ = false;
};
extern Graphics graphics;

} // namespace ae3
