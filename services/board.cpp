#include "board.h"

#include <algorithm>

namespace services {
namespace {

// What Sony's system modules take at both ends is not modelled in detail. The modules of the game are not loaded into
// memory here, so there is more room than on the console, never less.
constexpr std::uint32_t first_free = 0x00020000;
constexpr std::uint32_t end_of_free = 0x001F0000;

} // namespace

ClockBoard::ClockBoard(ae3::Outside& outside, Timing timing)
    : outside_(outside), timing_(timing), memory_(ae3::SecondProcessor::memory_size), heap_(first_free, end_of_free) {}

void ClockBoard::at(std::uint64_t cycle, std::function<void()> what) {
    appointments_.emplace(std::pair{std::max(cycle, now_), asked_++}, std::move(what));
}

std::span<std::uint8_t> ClockBoard::memory(std::uint32_t address, std::uint32_t size) {
    const std::uint32_t place = address & 0x1FFFFFFF;
    if (place > memory_.size() || size > memory_.size() - place) {
        std::ostringstream text;
        text << "second processor: no memory at 0x" << std::hex << address << ", 0x" << size << " bytes";
        throw std::out_of_range(text.str());
    }
    return std::span(memory_).subspan(place, size);
}

void ClockBoard::add(Event::Kind kind, std::uint32_t number, std::uint32_t address, Bytes data) {
    events_.push_back({kind, now_, number, address, std::move(data)});
}

void ClockBoard::answer(std::uint32_t number, Bytes data) {
    if (const auto size = sizes_.find(number); size != sizes_.end()) {
        data.resize(size->second);
        sizes_.erase(size);
    }
    add(Event::Kind::answer, number, 0, std::move(data));
}

void ClockBoard::copy(std::uint32_t main_address, View data) {
    add(Event::Kind::copy, 0, main_address, Bytes(data.begin(), data.end()));
}

void ClockBoard::command(std::uint32_t command, View packet) {
    add(Event::Kind::command, command, 0, Bytes(packet.begin(), packet.end()));
}

void ClockBoard::read_main(std::uint32_t main_address, std::span<std::uint8_t> to) {
    if (outside_.read_main(main_address, to)) return;
    std::ostringstream text;
    text << "second processor: the program does not give the main memory at 0x" << std::hex << main_address << ", 0x" << to.size() << " bytes";
    throw std::runtime_error(text.str());
}

void ClockBoard::run_to(std::uint64_t cycle) {
    while (!appointments_.empty() && appointments_.begin()->first.first <= cycle) {
        const auto next = appointments_.begin();
        now_ = std::max(now_, next->first.first);
        const auto what = std::move(next->second);
        appointments_.erase(next); // first: `what` may make new ones, also for now
        what();
    }
    now_ = std::max(now_, cycle);
}

std::uint64_t ClockBoard::next_event() const {
    return appointments_.empty() ? ~std::uint64_t{0} : appointments_.begin()->first.first;
}

void ClockBoard::restart() {
    appointments_.clear();
    sizes_.clear();
    std::ranges::fill(memory_, std::uint8_t{0});
    heap_ = Heap(first_free, end_of_free);
}

} // namespace services
