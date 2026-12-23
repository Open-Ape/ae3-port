#pragma once
// The connection to the second processor as the kernel offers it: registers, and transfers of memory. Sony's library builds
// commands and calls (RPC) from these and runs as it is. What the library expects from its counterpart on the other side is here:
// this object reads the packets that arrive there, asks the SecondProcessor, and sends packets back.
#include "call.h"
#include "second_processor.h"

#include <deque>
#include <functional>
#include <map>
#include <vector>

namespace ae3 {

class Sif {
public:
    void connect(SecondProcessor &other) { other_ = &other; }

    // Kernel calls
    std::uint32_t get_register(std::uint32_t number) const;
    void set_register(std::uint32_t number, std::uint32_t value);
    std::int32_t start_transfers(Address list, std::int32_t count); // sceSifSetDma: a number, or 0
    void receive() { receives_ = true; }                            // sceSifSetDChain: one more packet may come
    void stop_receiving() { receives_ = false; }
    bool receives() const { return receives_; }

    void run_to(std::uint64_t cycle);
    std::uint64_t next_event() const;

    // What the sound driver has made, once in a field: pairs of left and right, 48,000 in a second. Without a listener it is dropped.
    void on_sound(std::function<void(const std::vector<std::int16_t> &)> listener) { listener_ = std::move(listener); }
    void pass_sound_on();

private:
    struct Call {
        std::uint32_t function = 0; // for the log
        std::uint32_t server = 0;
        Address packet = 0, client = 0, receive = 0;
        std::uint32_t number = 0, size = 0;
        bool sends_end = false;
    };
    struct Packet {
        std::uint64_t cycle;
        Address data_to = 0;              // copied before the packet arrives
        std::vector<std::uint8_t> data;
        std::vector<std::uint8_t> bytes;  // empty: only the data
        Address to = 0;                   // 0: the main processor's buffer for commands, and an interrupt
    };

    void packet(std::span<const std::uint8_t> bytes);
    void bind(std::span<const std::uint8_t> bytes);
    void start_call(std::span<const std::uint8_t> bytes);
    void answer(std::uint32_t number, std::vector<std::uint8_t> data, std::uint64_t cycle);
    void send(std::uint32_t command, std::vector<std::uint32_t> words, std::uint64_t cycle, Address data_to = 0, std::vector<std::uint8_t> data = {});
    void queue(Packet packet);
    void take_events();

    SecondProcessor *other_ = nullptr;
    std::function<void(const std::vector<std::int16_t> &)> listener_;
    std::uint32_t main_flags_ = 0, other_flags_ = 0x70000; // MSFLG, SMFLG: the second processor has started, its libraries too
    std::map<std::uint32_t, std::uint32_t> system_;        // registers from 0x80000000 on: only memory of the kernel
    Address main_buffer_ = 0;                              // where the main processor wants packets
    bool receives_ = false;
    std::int32_t transfers_ = 0;
    std::vector<std::uint32_t> servers_;                   // the number of each bound service
    std::vector<std::vector<std::uint8_t>> buffers_;       // what was sent to it
    std::map<std::uint32_t, Call> calls_;                  // by the number of the second processor
    std::deque<Packet> packets_;                           // on their way to the main processor, in their order
    std::uint64_t restarted_ = ~0ull;                      // when the second processor will be ready again
};
extern Sif sif;

} // namespace ae3
