#include "processor.h"

#include "cards.h"
#include "disc.h"
#include "file3.h"
#include "modules.h"
#include "oddities.h" // common/
#include "pads.h"
#include "system_files.h"

#include <algorithm>

namespace services {
namespace {

// A command with this number sets a software register: two words, its index and its value. Sony's SIFCMD takes it itself.
constexpr std::uint32_t set_software_register = 0x80000001;

} // namespace

Processor::Processor(ae3::Outside& outside, Timing timing) : board_(outside, timing), sound_(board_, board_.all_memory()) { begin(); }

Processor::~Processor() = default;

void Processor::begin() {
    services_.push_back(std::make_unique<HeapService>(board_, drive_));
    services_.push_back(std::make_unique<ModuleService>(
        board_, drive_, [this](std::string_view name, const std::string& arguments) { module_started(name, arguments); }));
    services_.push_back(std::make_unique<Disc>(board_, drive_));
    services_.push_back(std::make_unique<SystemFiles>(board_));
}

void Processor::module_started(std::string_view name, const std::string& arguments) {
    if (name == "sg2iopm1") {
        sound_.start();
    } else if (name == "file3" || name == "file") {
        const auto format = name == "file" ? File3::Format::file : File3::Format::file3;
        services_.push_back(std::make_unique<File3>(board_, drive_, arguments, format));
    } else if (name == "mcserv") {
        services_.push_back(std::make_unique<Cards>(board_));
    } else if (name == "sio2man" || name == "sio2d" || name == "dbcman" || name == "ds1o" || name == "ds2o") {
        if (!pads_) {
            auto pads = std::make_unique<Pads>(board_);
            pads_ = pads.get();
            services_.push_back(std::move(pads));
        }
        pads_->loaded(name);
    }
    // The others offer nothing to the main processor: `libsd` serves the sound driver, `mcman` the card service, `sifcmd`
    // everybody. `padman` is on the disc, but the game uses the other modules for its pads.
}

Service* Processor::find(std::uint32_t server) const {
    const auto offers_it = [server](const Service& service) { return std::ranges::count(service.servers(), server) != 0; };
    if (offers_it(sound_)) return const_cast<SoundService*>(&sound_);
    for (const auto& service : services_)
        if (offers_it(*service)) return service.get();
    return nullptr;
}

std::uint32_t Processor::call(std::uint32_t server, std::uint32_t function, std::span<const std::uint8_t> sent,
                              std::uint32_t answer_size) {
    const std::uint32_t number = ++calls_;
    board_.expect(number, answer_size);
    try {
        Service* service = find(server);
        if (!service) Service::unknown(server, function);
        service->call(server, function, sent, answer_size, number);
    } catch (const std::runtime_error& problem) {
        // A function that is not here. Where the original does not know one either, it gives back the buffer in which the
        // packet has come (seen in the modules for pads and sound), so the game gets its own packet. That it gets an answer
        // at all matters most: it waits for one, and would stand still for ever.
        ae3::odd(problem.what());
        if (board_.owes(number)) board_.answer(number, Bytes(sent.begin(), sent.end()));
    }
    return number;
}

void Processor::command_with_data(std::uint32_t number, std::span<const std::uint8_t> packet, std::uint32_t data,
                                  std::uint32_t size) {
    bool taken = number == set_software_register;
    for (const auto& service : services_) taken = service->command(number, packet, data, size) || taken;
    if (taken) return;
    std::ostringstream text;
    text << "second processor: nobody listens to the command 0x" << std::hex << number;
    ae3::odd(text.str()); // Sony's library over there finds no function for it, and nothing happens
}

// The image names the versions of the system modules to start with. The services here stand for those of the one that the
// game asks for (IOPRP300.IMG).
void Processor::restart(const std::string&) {
    sound_.forget();
    pads_ = nullptr;
    services_.clear();
    board_.restart();
    drive_.restart();
    begin();
}

} // namespace services

std::unique_ptr<ae3::SecondProcessor> ae3::make_second_processor(Outside& outside) {
    return std::make_unique<services::Processor>(outside);
}
