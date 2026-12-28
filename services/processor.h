// The second processor as a whole: joins the services behind the contract (runtime/second_processor.h).
#pragma once

#include "board.h"
#include "drive.h"
#include "sound_service.h"

#include <memory>
#include <string_view>
#include <vector>

namespace services {

class Pads;

class Processor final : public ae3::SecondProcessor {
public:
    explicit Processor(ae3::Outside& outside, Timing timing = {});
    ~Processor() override;

    std::span<std::uint8_t> memory() override { return board_.all_memory(); }
    void run_to(std::uint64_t cycle) override { board_.run_to(cycle); }
    std::uint64_t next_event() const override { return board_.next_event(); }
    bool offers(std::uint32_t server) const override { return find(server) != nullptr; }
    std::uint32_t call(std::uint32_t server, std::uint32_t function, std::span<const std::uint8_t> sent,
                       std::uint32_t answer_size) override;
    void command(std::uint32_t number, std::span<const std::uint8_t> packet) override { command_with_data(number, packet, 0, 0); }
    void command_with_data(std::uint32_t number, std::span<const std::uint8_t> packet, std::uint32_t data, std::uint32_t size) override;
    std::vector<Event> take_events() override { return board_.take_events(); }
    void restart(const std::string& image) override;
    std::vector<std::int16_t> take_sound() override { return sound_.take(); }

    // What the load of a module of the game switches on. A test, which has no modules, calls it itself.
    void module_started(std::string_view name, const std::string& arguments);
    [[nodiscard]] ClockBoard& board() { return board_; } // for tests

private:
    void begin(); // what the system offers without a module of the game
    [[nodiscard]] Service* find(std::uint32_t server) const;

    ClockBoard board_;
    Drive drive_{board_}; // one for all that read from the disc
    std::vector<std::unique_ptr<Service>> services_;
    SoundService sound_; // not among them: it outlives a restart, because the sound goes on
    Pads* pads_ = nullptr; // one of `services_`, once a module for pads was loaded
    std::uint32_t calls_ = 0;
};

} // namespace services
