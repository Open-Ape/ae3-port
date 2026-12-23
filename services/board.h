// The board that the real program and the tests use: 2 MB of memory, a clock with appointments, and a list of what has
// happened for the main processor.
#pragma once

#include "heap.h"
#include "service.h"
#include "timing.h"

#include <map>
#include <utility>

namespace services {

class ClockBoard final : public Board {
public:
    using Event = ae3::SecondProcessor::Event;

    explicit ClockBoard(ae3::Outside& outside, Timing timing = {});

    [[nodiscard]] std::uint64_t now() const override { return now_; }
    void at(std::uint64_t cycle, std::function<void()> what) override;
    [[nodiscard]] std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) override;
    [[nodiscard]] Heap& heap() override { return heap_; }
    void answer(std::uint32_t number, Bytes data) override;
    void copy(std::uint32_t main_address, View data) override;
    void command(std::uint32_t command, View packet) override;
    void read_main(std::uint32_t main_address, std::span<std::uint8_t> to) override;
    [[nodiscard]] ae3::Outside& outside() override { return outside_; }
    [[nodiscard]] const Timing& timing() const override { return timing_; }

    [[nodiscard]] std::span<std::uint8_t> all_memory() { return memory_; }
    void run_to(std::uint64_t cycle);
    [[nodiscard]] std::uint64_t next_event() const; // ~0 if nothing waits
    [[nodiscard]] std::vector<Event> take_events() { return std::exchange(events_, {}); }

    // How long the answer to the call `number` may be. Without this it goes out as it is.
    void expect(std::uint32_t number, std::uint32_t answer_size) { sizes_[number] = answer_size; }
    [[nodiscard]] bool owes(std::uint32_t number) const { return sizes_.contains(number); } // it was not answered yet

    // Forgets appointments, unanswered calls and all memory. Time and events stay.
    void restart();

private:
    void add(Event::Kind kind, std::uint32_t number, std::uint32_t address, Bytes data);

    ae3::Outside& outside_;
    Timing timing_;
    std::vector<std::uint8_t> memory_;
    Heap heap_;
    std::uint64_t now_ = 0;
    std::uint64_t asked_ = 0;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::function<void()>> appointments_; // by cycle, then by order
    std::vector<Event> events_;
    std::map<std::uint32_t, std::uint32_t> sizes_;
};

} // namespace services
