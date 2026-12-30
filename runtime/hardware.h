#pragma once
// The PS2's hardware registers. They are not memory here: an access raises an exception, and this object answers (faults.h). Each
// register does what the console does. One that is not there yet stops the game with its name.
#include "call.h"
#include "dma.h"
#include "ipu.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ae3 {

struct Place;

class Hardware {
public:
    void install(); // before the game runs

    // Interrupts that are waiting and allowed, one bit each; the kernel takes them.
    std::uint32_t interrupts_waiting() const { return interrupts_ & interrupt_mask_; }
    std::uint32_t dma_interrupts_waiting() const { return dma_status_ & dma_status_ >> 16 & 0x3FF; }
    void interrupt_taken(bool dma, std::uint32_t number) { (dma ? dma_status_ : interrupts_) &= ~(1u << number); }
    bool allow_interrupt(bool dma, std::uint32_t number, bool allowed); // false: it was so already
    void raise(std::uint32_t cause) { interrupts_ |= 1u << cause; }
    void raise_dma(std::uint32_t channel) { dma_status_ |= 1u << channel; }
    void take_messages(); // that packets have for the processor: into CSR and SIGLBLID of the GS

    // Time: what is due until this cycle happens; and when the next thing happens by itself.
    void run_to(std::uint64_t cycle);
    std::uint64_t next_event() const;

    void read(Address address, void *to, std::uint32_t size);
    void write(Address address, const void *from, std::uint32_t size);
    static std::string name(Address address);

    // For the log: how often each instruction of the game has used a register
    struct Use {
        Address instruction, address;
        std::uint64_t count;
    };
    std::vector<Use> uses() const; // the most frequent first
    // The scratchpad calls of one extra model run on the game thread.
    // Other devices, interrupts and waits retain their ordinary timing.
    void extra_model(bool on);
    bool extra_scratchpad() const;
    bool scratchpad_idle() const { return dma_.scratchpad_idle(); }
    std::uint64_t accesses() const { return accesses_; }
    std::uint64_t fields() const { return published_field_.load(std::memory_order_relaxed); }
    std::uint64_t mask_of_graphics() const { return graphics_mask_; }
    void mask_graphics(std::uint64_t mask) { graphics_mask_ = mask; }

    struct PictureMode {
        bool interlaced;
        std::uint32_t standard; // 2: NTSC, 3: PAL, 0x50: 480p
        bool whole_frames;      // each field shows a picture of its own
    };
    void on_field(std::function<void()> action) { field_starts_ = std::move(action); }
    void stop_at_field(std::uint64_t field) { last_field_ = field; } // the game ends there with a report
    bool stopped_at_field() const { return field_ == last_field_; }  // it has ended because of that
    void set_picture_mode(PictureMode mode);
    PictureMode picture_mode() const { return mode_; }

    // What the television shows: PMODE to BGCOLOR (0x12000000 to 0x120000E0), one for every 16 bytes
    const std::array<std::uint64_t, 15> &picture_registers() const { return picture_; }

private:
    std::uint64_t value(Address address);
    void set(Address address, std::uint64_t value);
    static void enter(GameCall &call);          // after an exception
    static void enter_replaced(GameCall &call); // from an instruction that was replaced by a call
    static bool access(GameCall &call, Place &place, Address address, bool writes);
    void shorten_waiting(Address address);
    void serial_letter(char letter);
    void happens(std::uint64_t event); // in CSR

    std::uint32_t interrupts_ = 0, interrupt_mask_ = 0; // I_STAT, I_MASK
    std::uint32_t dma_status_ = 0;                      // D_STAT: interrupts in the lower half, which are allowed in the upper
    std::uint64_t graphics_status_ = 0, graphics_mask_ = 0x7F00; // the events in CSR; IMR
    std::uint64_t labels_ = 0; // SIGLBLID
    std::array<std::uint64_t, 15> picture_{};
    PictureMode mode_{};
    std::function<void()> field_starts_;
    Dma dma_;
    std::int32_t extra_thread_ = -1;
    unsigned extra_budget_ = 0;
    ipu::Chip movies_; // its registers, and those of DMA channels 3 and 4
    void take_movie_interrupts();
    void write_fifo(Address address, const void *from, std::uint32_t size);
    std::array<std::uint8_t, 16> fifo_{}, movie_data_{}, picture_data_{};
    Address fifo_half_ = 0; // the half that has come already
    bool halfway_ = false;  // the last access was the first half of 16 bytes: no interrupt may come now
    std::uint64_t field_ = 0, last_field_ = ~0ull; // that has started last; at which the run ends
    bool blank_ends_ = false;       // the end of its vertical blank has passed
    std::uint64_t accesses_ = 0;
    std::map<std::pair<Address, Address>, std::uint64_t> uses_; // by instruction and register

    // The last read, and how often it has been the same: a loop that waits
    Address last_address_ = 0;
    std::uint64_t last_value_ = 0;
    std::uint32_t repeated_ = 0;
    std::uint32_t still_reads_ = 0; // since ten seconds in which nothing has changed
    std::string serial_line_;
    std::atomic<std::uint64_t> published_field_{0}; // the watchdog and profiler also read the field number
};
extern Hardware hardware;

} // namespace ae3
