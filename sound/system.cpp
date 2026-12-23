#include "system.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace sound {
namespace {

constexpr std::uint32_t input_control = 0x1B0; // ADMAS
constexpr std::uint32_t next_core = 0x400;
constexpr std::uint16_t transfer_is_done = 0x80;

// Half a cycle for each byte, as ps2xIOP has it. How long the console takes is not known here; it matters only for how
// soon a sample that was just loaded can be used.
constexpr std::uint64_t cycles_for(std::size_t bytes) { return std::max<std::uint64_t>(bytes / 2, 64); }

} // namespace

std::span<std::uint8_t> System::memory(std::uint32_t address, std::uint32_t size) {
    const std::uint32_t place = address & 0x1FFFFFFF; // the IOP sees its memory at three places
    if (place > memory_.size() || size > memory_.size() - place)
        throw std::out_of_range("the sound driver was given an address outside the IOP's memory: " + std::to_string(address));
    return memory_.subspan(place, size);
}

void System::send(unsigned core, std::span<const std::uint8_t> from) {
    if (chip_.read(input_control + core * next_core) != 0) {
        chip_.feed(core, from);
        transfers_[core] = Transfer{0, chip_.input_consumed(core) + chip_.input_waiting(core)};
        // The first block is taken at once, but its transfer takes time as well.
        transfers_[core]->end = chip_.now() + cycles_for(from.size());
        return;
    }
    chip_.write_memory(core, from);
    chip_.set_status(core, transfer_is_done);
    transfers_[core] = Transfer{chip_.now() + cycles_for(from.size()), {}};
}

void System::receive(unsigned core, std::span<std::uint8_t> to) {
    std::ranges::copy(chip_.read_memory(core, static_cast<std::uint32_t>(to.size())), to.begin());
    chip_.set_status(core, transfer_is_done);
    transfers_[core] = Transfer{chip_.now() + cycles_for(to.size()), {}};
}

std::optional<std::uint64_t> System::next_event() const {
    std::optional<std::uint64_t> next;
    for (unsigned core = 0; core < transfers_.size(); ++core) {
        const auto& transfer = transfers_[core];
        if (!transfer) continue;
        std::uint64_t due = std::max(transfer->end, chip_.now());
        if (transfer->input_end) {
            if (chip_.read(input_control + core * next_core) == 0) continue; // switched off: it never ends
            if (chip_.input_waiting(core) != 0) due = std::max(due, chip_.next_input_time());
        }
        next = std::min(next.value_or(due), due);
    }
    return next;
}

void System::end_transfers() {
    for (unsigned core = 0; core < transfers_.size(); ++core) {
        const auto& transfer = transfers_[core];
        if (!transfer || transfer->end > chip_.now()) continue;
        if (transfer->input_end) {
            // Unsigned difference, because the count of bytes starts again at 0 some day.
            if (static_cast<std::int32_t>(*transfer->input_end - chip_.input_consumed(core)) > 0) continue;
            if (chip_.read(input_control + core * next_core) == 0) continue;
        }
        transfers_[core].reset(); // before the driver hears of it: it may start the next one at once
        driver_.transfer_done(core);
    }
    run_threads();
}

void System::run_threads() {
    while (driver_.run_waiting()) {}
}

void System::run_to(std::uint64_t cycle) {
    for (auto next = next_event(); next && *next <= cycle; next = next_event()) {
        chip_.run_to(*next);
        end_transfers();
    }
    chip_.run_to(cycle);
}

void System::call(std::uint32_t function, std::span<const std::uint8_t> data) {
    driver_.call(function, data);
    run_threads();
    while (driver_.calling()) {
        const auto next = next_event();
        if (!next) throw std::runtime_error("a call to the sound driver waits for a transfer that nobody started");
        run_to(*next);
    }
}

} // namespace sound
