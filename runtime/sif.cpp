#include "sif.h"

#include "clock.h"
#include "hardware.h"
#include "log.h"

#include "oddities.h" // common/

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace ae3 {

Sif sif;

namespace {

// Addresses of the second processor that only this file knows. They lie behind its 2 MB, so nothing of its own can be there: the
// buffer for commands, and one for each service that the game has bound.
constexpr Address command_buffer = 0x00200000;
constexpr Address first_buffer = 0x01000000, buffer_step = 0x00100000;

enum Command : std::uint32_t { // of Sony's library, known from both directions
    change_address = 0x80000000, set_register_of_library = 0x80000001, initialise = 0x80000002, restart = 0x80000003,
    call_ends = 0x80000008, bind_service = 0x80000009, call_service = 0x8000000A, get_data = 0x8000000C
};
enum Flag : std::uint32_t { commands_ready = 0x20000, processor_ready = 0x10000, started = 0x40000 };

// The way through the interrupt of the second processor and back takes about a tenth of a millisecond.
constexpr std::uint64_t answer_time = Clock::cycles_per_second / 10'000;
// Restarting it takes much longer. The game only waits for it.
constexpr std::uint64_t restart_time = Clock::cycles_per_second / 4;

struct Transfer { // for sceSifSetDma
    Address from, to;
    std::uint32_t size, attributes;
};

std::uint32_t word(std::span<const std::uint8_t> bytes, std::size_t index)
{
    std::uint32_t value = 0;
    if (index * 4 + 4 <= bytes.size())
        std::memcpy(&value, bytes.data() + index * 4, 4);
    return value;
}

} // namespace

std::uint32_t Sif::get_register(std::uint32_t number) const
{
    switch (number) {
    case 1: return main_buffer_;
    case 2: return command_buffer;
    case 3: return main_flags_;
    case 4: return other_flags_;
    default: break;
    }
    if (number < 0x80000000) // not known on the console either; the library uses 1 to 4
        odd("reads register " + std::to_string(number) + " of the connection to the second processor, which is not known");
    const auto found = system_.find(number);
    return found == system_.end() ? 0 : found->second;
}

void Sif::set_register(std::uint32_t number, std::uint32_t value)
{
    switch (number) {
    case 1: main_buffer_ = value; return;
    case 3: main_flags_ |= value; return;  // each side sets its own flags and takes back those of the other
    case 4: other_flags_ &= ~value; return;
    default: break;
    }
    if (number < 0x80000000)
        return odd("writes register " + std::to_string(number) + " of the connection to the second processor, which is not known");
    system_[number] = value;
}

std::int32_t Sif::start_transfers(Address list, std::int32_t count)
{
    for (std::int32_t i = 0; i < count; i++) {
        const auto t = *at<const Transfer>(list + static_cast<Address>(i) * sizeof(Transfer));
        const std::span<const std::uint8_t> data(at<const std::uint8_t>(t.from), t.size);
        const Address to = t.to & 0x1FFFFFFF;
        if (to == command_buffer) {
            packet(data);
        } else if (to >= first_buffer && (to - first_buffer) / buffer_step < buffers_.size() && (to - first_buffer) % buffer_step == 0) {
            buffers_[(to - first_buffer) / buffer_step].assign(data.begin(), data.end());
        } else if (std::uint64_t{to} + t.size <= SecondProcessor::memory_size) {
            std::copy(data.begin(), data.end(), other_->memory().begin() + to);
        } else { // it has 2 MB: the data goes nowhere
            odd("sends data to an address that the second processor does not have");
        }
    }
    return ++transfers_;
}

// What the library of the second processor does with a packet that has arrived
void Sif::packet(std::span<const std::uint8_t> bytes)
{
    const std::uint32_t command = word(bytes, 2);
    switch (command) {
    case change_address: main_buffer_ = word(bytes, 4); return;
    case initialise:
        if (word(bytes, 3) == 0)
            main_buffer_ = word(bytes, 4);
        else // the part for calls is ready too: it says so in register 0 of the main processor's library
            send(set_register_of_library, {0, 1}, console_time.now() + answer_time);
        return;
    case restart: {
        const std::string image(reinterpret_cast<const char *>(bytes.data()) + 24, std::min<std::size_t>(word(bytes, 4), bytes.size() - 24));
        tell("The second processor starts again: %s", image.c_str());
        other_->restart(image);
        calls_.clear();
        packets_.clear();
        restarted_ = console_time.now() + restart_time;
        return;
    }
    case bind_service: return bind(bytes);
    case call_service: return start_call(bytes);
    case get_data: {
        const std::uint32_t from = word(bytes, 8), to = word(bytes, 9), size = word(bytes, 10);
        std::vector<std::uint8_t> data(std::min<std::uint32_t>(size, SecondProcessor::memory_size));
        if (std::uint64_t{from} + size > SecondProcessor::memory_size) // it has 2 MB: zeros come from there
            odd("asks for data that the second processor does not have");
        else
            std::copy_n(other_->memory().begin() + from, size, data.begin());
        send(call_ends, {word(bytes, 4), word(bytes, 5), word(bytes, 6), word(bytes, 7), get_data}, console_time.now() + answer_time, to, std::move(data));
        return;
    }
    default: break;
    }
    if (command >= 0x80000000 && command != set_register_of_library) // that one is for the services, which look at the registers. For others the library over there has no function to call
        return odd("sends the command " + std::to_string(command) + " to the second processor, which is not known");
    if (const std::uint32_t size = word(bytes, 0) >> 8) // the data has arrived before the packet, at the address in the header
        other_->command_with_data(command, bytes.subspan(16), word(bytes, 1) & 0x1FFFFFFF, size);
    else
        other_->command(command, bytes.subspan(16));
    take_events();
}

void Sif::bind(std::span<const std::uint8_t> bytes)
{
    const std::uint32_t service = word(bytes, 8);
    Address server = 0;
    if (other_->offers(service)) {
        server = first_buffer + buffer_step * static_cast<Address>(servers_.size());
        servers_.push_back(service);
        buffers_.emplace_back();
        tell("Service %08X of the second processor is bound", service);
    }
    send(call_ends, {word(bytes, 4), word(bytes, 5), word(bytes, 6), word(bytes, 7), bind_service, server, server, 0},
         console_time.now() + answer_time);
}

void Sif::start_call(std::span<const std::uint8_t> bytes)
{
    const Address server = word(bytes, 13);
    const std::size_t index = (server - first_buffer) / buffer_step;
    if (server < first_buffer || index >= servers_.size())
        throw std::runtime_error("calls a service of the second processor that it has not bound");
    const std::uint32_t size = word(bytes, 9);
    auto &buffer = buffers_[index];
    buffer.resize(size);
    remember("a service of the second processor, with its number, function and size", servers_[index], word(bytes, 8), size, word(bytes, 11));
    const std::uint32_t number = other_->call(servers_[index], word(bytes, 8), buffer, word(bytes, 11));
    calls_[number] = {.function = word(bytes, 8), .server = servers_[index], .packet = word(bytes, 5), .client = word(bytes, 7),
                      .receive = word(bytes, 10), .number = word(bytes, 6), .size = word(bytes, 11), .sends_end = word(bytes, 12) != 0};
    take_events();
}

void Sif::answer(std::uint32_t number, std::vector<std::uint8_t> data, std::uint64_t cycle)
{
    const auto found = calls_.find(number);
    if (found == calls_.end()) // a mistake of this program
        return odd("gets an answer from the second processor to a call that nobody made");
    const Call call = found->second;
    calls_.erase(found);
    data.resize(call.size);
    if (call.sends_end)
        return send(call_ends, {0, call.packet, call.number, call.client, call_service, 0, 0, 0}, cycle, call.receive, std::move(data));
    // Nobody waits and there is no function to call: the other side only marks the packet as free.
    queue({cycle, call.receive, std::move(data), std::vector<std::uint8_t>(64), call.packet});
}

void Sif::send(std::uint32_t command, std::vector<std::uint32_t> words, std::uint64_t cycle, Address data_to, std::vector<std::uint8_t> data)
{
    std::vector<std::uint32_t> all{static_cast<std::uint32_t>(16 + words.size() * 4) | static_cast<std::uint32_t>(data.size()) << 8, data_to, command, 0};
    all.insert(all.end(), words.begin(), words.end());
    std::vector<std::uint8_t> bytes(all.size() * 4);
    std::memcpy(bytes.data(), all.data(), bytes.size());
    queue({cycle, data_to, std::move(data), std::move(bytes), 0});
}

void Sif::queue(Packet packet) // in the order of their time
{
    const auto place = std::upper_bound(packets_.begin(), packets_.end(), packet.cycle, [](std::uint64_t c, const Packet &p) { return c < p.cycle; });
    packets_.insert(place, std::move(packet));
}

void Sif::take_events()
{
    for (auto &event : other_->take_events()) {
        const std::uint64_t cycle = event.cycle * Clock::per_second_processor_cycle + answer_time;
        switch (event.kind) {
        case SecondProcessor::Event::Kind::answer: answer(event.number, std::move(event.data), cycle); break;
        case SecondProcessor::Event::Kind::copy: queue({cycle, event.address, std::move(event.data), {}, 0}); break;
        case SecondProcessor::Event::Kind::command: {
            std::vector<std::uint32_t> words((event.data.size() + 3) / 4);
            std::memcpy(words.data(), event.data.data(), event.data.size());
            send(event.number, std::move(words), cycle);
            break;
        }
        }
    }
}

void Sif::pass_sound_on()
{
    if (!other_)
        return;
    const auto sound = other_->take_sound(); // also without a listener: it would pile up
    if (listener_ && !sound.empty())
        listener_(sound);
}

void Sif::run_to(std::uint64_t cycle)
{
    if (!other_)
        return;
    if (cycle >= restarted_) {
        other_flags_ |= processor_ready | commands_ready | started;
        restarted_ = ~0ull;
    }
    other_->run_to(cycle / Clock::per_second_processor_cycle);
    take_events();
    while (!packets_.empty() && packets_.front().cycle <= cycle) {
        Packet &p = packets_.front();
        const bool command = !p.bytes.empty() && !p.to;
        if (command && !receives_)
            break; // the main processor has not taken the last one yet
        std::copy(p.data.begin(), p.data.end(), at(p.data_to));
        std::copy(p.bytes.begin(), p.bytes.end(), at(p.to ? p.to : main_buffer_ & 0x1FFFFFFF));
        if (command) {
            receives_ = false;
            hardware.raise_dma(5);
        }
        packets_.pop_front();
    }
}

std::uint64_t Sif::next_event() const
{
    if (!other_)
        return Clock::never;
    std::uint64_t next = other_->next_event();
    next = next == ~0ull ? Clock::never : next * Clock::per_second_processor_cycle;
    next = std::min(next, restarted_);
    if (!packets_.empty() && (receives_ || packets_.front().bytes.empty() || packets_.front().to))
        next = std::min(next, packets_.front().cycle);
    return next;
}

} // namespace ae3
