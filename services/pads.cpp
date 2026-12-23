#include "pads.h"

#include "timing.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace services {
namespace {

constexpr std::int32_t kind_pad = 1;
constexpr int most_tries = 10;
constexpr std::uint16_t mode_digital = 4, mode_analog = 7; // as the pad numbers them
constexpr std::uint32_t pictures_between_looks = 60; // for each port; the two take turns

// The four services' buffers lie one behind the other, and one function writes its result into the next one.
constexpr std::size_t small_packet = 144, large_packet = 8336;
constexpr std::size_t large_at = small_packet, first_quick_at = large_at + large_packet;
constexpr std::size_t second_quick_at = first_quick_at + small_packet, all_packets = second_quick_at + small_packet;

// Places in a report for the main processor.
constexpr std::size_t report_state = 0, report_all = 1, report_size = 2, report_profile_size = 3, report_answered = 4;
constexpr std::size_t report_data = 28, report_data_room = 32, report_count = 124;

// Which values a report has, a bit for each: 16 buttons (a digital pad has no L3 and R3), 4 sticks, 12 pressures.
using Profile = std::array<std::uint8_t, 4>;
constexpr Profile digital_profile{0xF9, 0xFF, 0x00, 0x00}, analog_profile{0xFF, 0xFF, 0x0F, 0x00};
constexpr Profile pressure_profile{0xFF, 0xFF, 0xFF, 0xFF};
constexpr std::uint8_t both_motors = 3;

using Command = DualShock2::Command;

[[noreturn]] void stop(const std::string& what) { throw std::runtime_error("pads: " + what); }

// The analog and the digital value of a button come from different parts of the pad. DS2O lets the digital one decide.
void make_pressures_fit(std::span<std::uint8_t> answer) {
    // For Up Right Down Left, L2 R2 L1 R1, Triangle Circle Cross Square: where its pressure is in the answer.
    static constexpr std::array<std::uint8_t, 12> places{11, 9, 12, 10, 19, 20, 17, 18, 13, 14, 15, 16};
    const unsigned pressed = ~(answer[3] >> 4u | static_cast<unsigned>(answer[4]) << 4u);
    for (std::size_t i = 0; i < places.size(); ++i) {
        std::uint8_t& pressure = answer[places[i]];
        if (!(pressed >> i & 1u)) pressure = 0;
        else if (pressure == 0) pressure = 1;
    }
}

[[nodiscard]] const Profile* profile_of(std::uint8_t id, bool with_pressure) {
    if (id == DualShock2::id_digital) return &digital_profile;
    if (id == DualShock2::id_analog) return &analog_profile;
    return id == DualShock2::id_pressure && with_pressure ? &pressure_profile : nullptr;
}

} // namespace

// ---- DBCMAN's lists

bool DeviceLinks::fit(const Socket& socket, const Device& device) {
    if ((socket.option & same_kind) && socket.kind != device.kind) return false;
    if ((socket.option & same_port) && (socket.port != device.port || socket.slot != device.slot)) return false;
    if ((socket.option & same_number) && socket.number != device.number) return false;
    return !(socket.option & same_name) || socket.name[0] == 0;
}

void DeviceLinks::link(std::int32_t socket, std::int32_t device) {
    const auto place = std::ranges::find(links_, nobody, &Link::socket);
    if (place == links_.end()) return; // cannot be: there are as many as sockets
    *place = {socket, device};
    sockets_[static_cast<std::size_t>(socket)].state = Socket::State::linked;
    devices_[static_cast<std::size_t>(device)].state = Device::State::linked;
}

std::int32_t DeviceLinks::add_socket(const Socket& wanted) {
    const auto place = std::ranges::find(sockets_, Socket::State::free, &Socket::state);
    if (place == sockets_.end()) return nobody;
    *place = wanted;
    place->state = Socket::State::waiting;
    const auto number = static_cast<std::int32_t>(place - sockets_.begin());
    const auto device = std::ranges::find_if(
        devices_, [&](const Device& d) { return d.state == Device::State::waiting && fit(*place, d); });
    if (device != devices_.end()) link(number, static_cast<std::int32_t>(device - devices_.begin()));
    return number;
}

bool DeviceLinks::remove_socket(std::int32_t socket) {
    if (!has_socket(socket)) return false;
    if (const auto old = std::ranges::find(links_, socket, &Link::socket); old != links_.end()) {
        devices_[static_cast<std::size_t>(old->device)].state = Device::State::waiting;
        *old = {};
    }
    sockets_[static_cast<std::size_t>(socket)].state = Socket::State::free;
    return true;
}

std::int32_t DeviceLinks::add_device(std::int32_t kind, std::int32_t number) {
    const auto place = std::ranges::find(devices_, Device::State::free, &Device::state);
    if (place == devices_.end()) return nobody;
    *place = {Device::State::absent, kind, number};
    return static_cast<std::int32_t>(place - devices_.begin());
}

void DeviceLinks::device_comes(std::int32_t device, std::int32_t port, std::int32_t slot) {
    Device& d = devices_.at(static_cast<std::size_t>(device));
    d.state = Device::State::waiting;
    d.port = port;
    d.slot = slot;
    const auto socket =
        std::ranges::find_if(sockets_, [&](const Socket& s) { return s.state == Socket::State::waiting && fit(s, d); });
    if (socket != sockets_.end()) link(static_cast<std::int32_t>(socket - sockets_.begin()), device);
}

void DeviceLinks::device_goes(std::int32_t device) {
    Device& d = devices_.at(static_cast<std::size_t>(device));
    if (const auto old = std::ranges::find(links_, device, &Link::device); old != links_.end()) {
        sockets_[static_cast<std::size_t>(old->socket)].state = Socket::State::waiting;
        *old = {};
    }
    d.state = Device::State::absent;
    d.port = d.slot = nobody;
}

bool DeviceLinks::has_socket(std::int32_t socket) const {
    return socket >= 0 && socket < places && sockets_[static_cast<std::size_t>(socket)].state != Socket::State::free;
}

std::int32_t DeviceLinks::device_of(std::int32_t socket) const {
    const auto found = std::ranges::find(links_, socket, &Link::socket);
    return found == links_.end() ? nobody : found->device;
}

std::int32_t DeviceLinks::socket_of(std::int32_t device) const {
    const auto found = std::ranges::find(links_, device, &Link::device);
    return found == links_.end() ? nobody : found->socket;
}

std::int32_t DeviceLinks::device_in(std::int32_t port, std::int32_t slot) const {
    const auto found = std::ranges::find_if(devices_, [&](const Device& d) {
        const bool there = d.state == Device::State::waiting || d.state == Device::State::linked;
        return there && d.port == port && d.slot == slot;
    });
    return found == devices_.end() ? nobody : static_cast<std::int32_t>(found - devices_.begin());
}

// ---- The modules

Pads::Pads(Board& board) : board_(board), packets_(all_packets) {}

void Pads::loaded(std::string_view module) {
    if (module == "dbcman") {
        dbcman_ = true;
    } else if (module == "sio2d") {
        if (std::exchange(sio2d_, true)) return; // a second one finds its name taken and goes
        const std::uint64_t picture = board_.timing().picture;
        const std::uint64_t begin = board_.now() / picture * picture;
        blank_begins(begin);
        blank_ends(begin);
    } else if (module == "ds1o" || module == "ds2o") {
        if (!dbcman_ || !sio2d_) stop(std::string(module) + " needs dbcman and sio2d before it");
        add_driver(module == "ds1o" ? Kind::ds1o : Kind::ds2o);
    }
}

std::vector<std::uint32_t> Pads::servers() const {
    if (!dbcman_) return {};
    return {general, large, first_quick, second_quick};
}

void Pads::add_driver(Kind kind) {
    const std::int32_t device = links_.add_device(kind_pad, 0);
    if (device == DeviceLinks::nobody) stop("more than 16 drivers");
    drivers_.push_back({.kind = kind, .device = device});
    // SIO2D does not wait for its next look when a driver comes. One pad is enough for it.
    for (unsigned port = 0; port < ports && !look_for_pad(port); ++port) {}
}

// ---- The line to the controllers

bool Pads::exchange(std::int32_t number, View sent, std::span<std::uint8_t> answer) {
    Port& port = port_.at(static_cast<std::size_t>(number));
    const auto outside = static_cast<unsigned>(number);
    const ae3::Pad pad = board_.outside().pad(outside);
    bool answered = false;
    if (pad.connected) {
        answered = port.controller.exchange(sent, answer, pad);
    } else {
        port.controller.power_off(); // also its motors
        std::ranges::fill(answer, std::uint8_t{0xFF});
    }
    const bool small = port.controller.small_motor();
    const std::uint8_t strong = port.controller.large_motor();
    if (small != port.small || strong != port.large) {
        port.small = small;
        port.large = strong;
        board_.outside().rumble(outside, small, strong);
    }
    return answered;
}

bool Pads::exchange(Driver& driver, View sent, std::span<std::uint8_t> answer) {
    const bool answered = exchange(driver.port, sent, answer);
    driver.answered = answered ? 1 : 0;
    return answered;
}

bool Pads::setting(Driver& driver, Command command, View data, std::array<std::uint8_t, 9>& answer) {
    std::array<std::uint8_t, 9> sent{1, static_cast<std::uint8_t>(command)};
    std::ranges::copy(data, sent.begin() + 3);
    return exchange(driver, sent, answer);
}

bool Pads::setting(Driver& driver, Command command, View data) {
    std::array<std::uint8_t, 9> answer{};
    return setting(driver, command, data, answer);
}

// ---- SIO2D: finds pads

void Pads::blank_begins(std::uint64_t cycle) {
    const std::uint64_t next = cycle + board_.timing().picture;
    board_.at(next, [this, next] {
        // All drivers wake up now. Who gives up its pad has nothing to ask, and is done before the first pad has
        // answered.
        for (Driver& driver : drivers_)
            if (driver.busy && driver.phase == Driver::Phase::leaving) leave(driver);
        for (Driver& driver : drivers_)
            if (driver.busy) picture(driver);
        blank_begins(next);
    });
}

void Pads::blank_ends(std::uint64_t cycle) {
    const std::uint64_t blank = board_.timing().picture / 12; // about 22 of 262 lines
    const std::uint64_t next = cycle + blank > board_.now() ? cycle : cycle + board_.timing().picture;
    board_.at(next + blank, [this, next] {
        const std::uint32_t place = looked_++ % pictures_between_looks;
        // A quarter earlier and later it looks for memory cards, but no module offers a driver for them.
        if (place == 0) look_for_pad(0);
        if (place == pictures_between_looks / 2) look_for_pad(1);
        blank_ends(next + board_.timing().picture);
    });
}

bool Pads::look_for_pad(unsigned number) {
    Port& port = port_[number];
    if (drivers_.empty() || port.driver) return false;
    constexpr std::array<std::uint8_t, 5> sent{1, static_cast<std::uint8_t>(Command::report)};
    std::array<std::uint8_t, 5> answer{};
    if (!exchange(static_cast<std::int32_t>(number), sent, answer)) return false;
    port.id = answer[1];
    const auto idle = std::ranges::find(drivers_, false, &Driver::busy);
    if (idle == drivers_.end()) return false;
    take(*idle, number);
    return true;
}

void Pads::take(Driver& driver, unsigned port) {
    port_[port].driver = &driver;
    driver.busy = true;
    driver.phase = Driver::Phase::setup;
    driver.step = Step::open_settings;
    driver.state = State::starting;
    driver.port = static_cast<std::int32_t>(port);
    driver.slot = 0;
    driver.tries = driver.index = driver.model = driver.motors = 0;
    driver.digital_found = driver.analog_found = 0;
    driver.connected = false;
    driver.actuators.fill(0);
    driver.pictures = 0;
}

// ---- DS1O and DS2O: one pad each

void Pads::picture(Driver& driver) {
    switch (driver.phase) {
    case Driver::Phase::setup:
        switch (setup(driver)) {
        case Outcome::goes_on: return;
        case Outcome::lost: driver.phase = Driver::Phase::leaving; return;
        case Outcome::done: break;
        }
        links_.device_comes(driver.device, driver.port, driver.slot);
        if (const std::int32_t socket = links_.socket_of(driver.device); socket != DeviceLinks::nobody) {
            connected_[static_cast<std::size_t>(socket)] = 1;
            copy_connections();
        }
        driver.connected = true;
        driver.phase = Driver::Phase::reports;
        driver.tries = 0;
        break;
    case Driver::Phase::reports:
        if (poll(driver) == Outcome::lost) {
            driver.phase = Driver::Phase::leaving;
            driver.state = State::starting;
            return;
        }
        break;
    case Driver::Phase::leaving: return;
    }
    send_report(driver);
}

Pads::Outcome Pads::setup(Driver& driver) {
    const Step before = driver.step;
    const Outcome outcome = setup_step(driver);
    if (outcome == Outcome::goes_on && driver.step != before) driver.tries = 0;
    return outcome;
}

Pads::Outcome Pads::setup_step(Driver& driver) {
    const auto next = [&] {
        driver.step = static_cast<Step>(static_cast<int>(driver.step) + 1);
        driver.index = 0;
        return Outcome::goes_on;
    };
    const auto again = [&] { return ++driver.tries >= most_tries ? Outcome::lost : Outcome::goes_on; };
    const auto next_index = [&](int end) { return ++driver.index < end ? Outcome::goes_on : next(); };
    const std::array<std::uint8_t, 1> index{driver.index};
    std::array<std::uint8_t, 9> answer{};
    const auto ask = [&](Command command, View data) {
        return setting(driver, command, data, answer) && answer[1] == DualShock2::id_settings;
    };

    switch (driver.step) {
    case Step::open_settings: {
        const Outcome opened = open_settings(driver);
        return opened == Outcome::done ? next() : opened;
    }
    case Step::ask_model:
        if (ask(Command::ask_model, {})) {
            driver.model = answer[3];
            driver.modes = answer[4];
            driver.analog_now = answer[5];
            driver.motors = answer[6];
            driver.combinations = answer[7];
            next();
        } else if (again() == Outcome::lost) {
            return Outcome::lost;
        }
        // DS2O takes no pad without pressure. If the very first question is not answered, it does not ask again.
        return driver.kind == Kind::ds2o && !(driver.model & 2) ? Outcome::lost : Outcome::goes_on;
    case Step::set_digital: {
        constexpr std::array<std::uint8_t, 2> digital{0, 0};
        if (driver.analog_now == 0 || setting(driver, Command::set_mode, digital)) return next();
        return again();
    }
    case Step::ask_motors:
        return ask(Command::ask_motor, index) ? next_index(driver.motors) : again();
    case Step::ask_combinations:
        return ask(Command::ask_combination, index) ? next_index(driver.combinations) : again();
    case Step::ask_modes: {
        if (!ask(Command::ask_mode, index)) return again();
        const auto mode = static_cast<std::uint16_t>(answer[5] << 8 | answer[6]);
        if (driver.index >= driver.mode_ids.size()) stop("a pad with more than four modes");
        driver.mode_ids[driver.index] = mode;
        if (mode == mode_digital) driver.digital_found = 1;
        if (mode == mode_analog) driver.analog_found = 1;
        return next_index(driver.modes);
    }
    case Step::set_analog: {
        const Outcome set = set_analog(driver);
        return set == Outcome::done ? next() : set;
    }
    case Step::assign_motors: {
        constexpr std::array<std::uint8_t, 6> small_first{0, 1, 0xFF, 0xFF, 0xFF, 0xFF};
        if (!setting(driver, Command::assign_motors, small_first)) return again();
        if (driver.kind == Kind::ds2o && driver.model & 2) return next();
        driver.step = Step::close_settings;
        return Outcome::goes_on;
    }
    case Step::ask_pressures:
    case Step::ask_pressures_again: return setting(driver, Command::ask_pressures, {}) ? next() : again();
    case Step::choose_pressures: {
        constexpr std::array<std::uint8_t, 4> all{0xFF, 0xFF, 3, 0};
        const bool chosen = setting(driver, Command::choose_pressures, all, answer) && answer[8] == DualShock2::good;
        return chosen ? next() : again();
    }
    case Step::reference_voltages: {
        const std::array<std::uint8_t, 2> voltage{driver.index, 2};
        const bool set = setting(driver, Command::reference_voltage, voltage, answer) && answer[8] == DualShock2::good;
        return set ? next_index(12) : again();
    }
    case Step::close_settings: return setting(driver, Command::settings, {}) ? next() : again();
    case Step::first_report: {
        constexpr std::array<std::uint8_t, 5> sent{1, static_cast<std::uint8_t>(Command::report)};
        std::array<std::uint8_t, 5> report{};
        if (!exchange(driver, sent, report)) return again();
        driver.id = report[1];
        driver.report_size = (driver.id & 0x0Fu) * 2 + 3;
        if (!profile_of(driver.id, true)) return Outcome::lost;
        driver.first_id = driver.id;
        return Outcome::done;
    }
    }
    return Outcome::lost;
}

Pads::Outcome Pads::open_settings(Driver& driver) {
    driver.id = port_[static_cast<std::size_t>(driver.port)].id;
    const auto again = [&] { return ++driver.tries >= most_tries ? Outcome::lost : Outcome::goes_on; };
    if (driver.id == DualShock2::id_settings) {
        // Someone left them open: close them and let the pad be found again.
        if (setting(driver, Command::settings, {}) || again() == Outcome::lost) return Outcome::lost;
    }
    // Before the settings are open, a question is as long as a report.
    std::array<std::uint8_t, 33> sent{1, static_cast<std::uint8_t>(Command::settings), 0, 1}, answer{};
    const std::size_t size = (driver.id & 0x0Fu) * 2 + 3;
    return exchange(driver, View(sent).first(size), std::span(answer).first(size)) ? Outcome::done : again();
}

Pads::Outcome Pads::set_analog(Driver& driver) {
    if (driver.digital_found && !driver.analog_found) return Outcome::lost;
    if (!driver.digital_found) { // a pad that the driver does not know: its mode stays
        driver.step = Step::close_settings;
        return Outcome::goes_on;
    }
    const auto place = std::ranges::find(driver.mode_ids, mode_analog) - driver.mode_ids.begin();
    const std::array<std::uint8_t, 2> mode{static_cast<std::uint8_t>(place), 3}; // 3: the button on the pad is locked
    if (setting(driver, Command::set_mode, mode)) return Outcome::done;
    return ++driver.tries >= most_tries ? Outcome::lost : Outcome::goes_on;
}

Pads::Outcome Pads::poll(Driver& driver) {
    std::array<std::uint8_t, 64> sent{1, static_cast<std::uint8_t>(Command::report)}, answer{};
    std::ranges::copy(driver.actuators, sent.begin() + 3);
    const std::size_t size = driver.report_size;
    if (!exchange(driver, View(sent).first(size), std::span(answer).first(size))) {
        driver.state = State::no_answer;
        return ++driver.tries >= most_tries ? Outcome::lost : Outcome::goes_on;
    }
    if (driver.kind == Kind::ds2o && answer[1] == DualShock2::id_pressure) make_pressures_fit(answer);
    std::copy_n(answer.begin(), size, driver.report.begin());
    driver.tries = 0;
    driver.state = State::stable;
    return std::exchange(driver.id, answer[1]) == answer[1] ? Outcome::goes_on : Outcome::lost; // another pad, or mode
}

void Pads::send_report(Driver& driver) {
    auto& packet = driver.packet;
    const std::uint32_t count = driver.pictures++;
    put(packet, report_count, count); // the main processor takes the copy with the higher one
    packet[report_state] = static_cast<std::uint8_t>(driver.state);
    if (driver.state == State::stable) {
        const auto data = std::span(packet).subspan(report_data, report_data_room);
        std::ranges::fill(data, std::uint8_t{0});
        std::size_t size = (driver.id & 0x0Fu) * 2;
        const Profile* profile = profile_of(driver.id, driver.kind == Kind::ds2o);
        packet[report_profile_size] = sizeof(Profile);
        packet[report_all] = static_cast<std::uint8_t>(size + sizeof(Profile));
        packet[report_size] = static_cast<std::uint8_t>(size);
        put(packet, report_answered, driver.answered);
        const std::uint8_t* from = driver.report.data() + 3;
        if (driver.id == DualShock2::id_digital) { // the buttons close up over the missing L3 and R3
            data[0] = static_cast<std::uint8_t>((from[0] & 1) | (from[0] & 0xF8) >> 2 | from[1] << 6);
            data[1] = static_cast<std::uint8_t>(from[1] >> 2);
        } else {
            std::copy_n(from, size, data.begin());
        }
        if (!profile) return; // DS1O and a pad that sends pressures: nothing is copied
        std::ranges::copy(*profile, data.begin() + static_cast<std::ptrdiff_t>(size));
    }
    const std::int32_t socket = links_.socket_of(driver.device);
    if (socket != DeviceLinks::nobody) board_.copy(links_.socket(socket).report[count % 2], packet);
}

void Pads::leave(Driver& driver) {
    if (driver.connected) {
        if (const std::int32_t socket = links_.socket_of(driver.device); socket != DeviceLinks::nobody) {
            connected_[static_cast<std::size_t>(socket)] = 0;
            copy_connections();
        }
        links_.device_goes(driver.device);
    }
    port_[static_cast<std::size_t>(driver.port)].driver = nullptr;
    driver.busy = false;
}

// ---- DBCMAN's calls

void Pads::copy_connections() {
    if (work_address_ == 0) return;
    // The table has 64 bytes. The original copies 128, and so two entries of its list of devices are in it as well. The
    // addresses of the drivers' functions in them stay 0: no module lies in memory here, and nobody reads them.
    std::array<std::uint8_t, 128> data{};
    for (std::size_t i = 0; i < connected_.size(); ++i) put(data, i * 4, connected_[i]);
    const auto device = [&](std::size_t number, std::size_t at, bool whole) {
        const DeviceLinks::Device& d = links_.devices()[number];
        put(data, at, static_cast<std::uint32_t>(d.state));
        put(data, at + 4, d.kind);
        put(data, at + 8, d.number);
        if (!whole || d.state == DeviceLinks::Device::State::free) return;
        put(data, at + 16, d.port);
        put(data, at + 20, d.slot);
    };
    device(0, 72, true);
    device(1, 112, false);
    board_.copy(work_address_, data);
}

Pads::Driver& Pads::driver_of(std::int32_t device) {
    const auto found = std::ranges::find(drivers_, device, &Driver::device);
    if (found == drivers_.end()) stop("a device without a driver");
    return *found;
}

struct Pads::Transfer {
    std::span<std::uint8_t> packet;
    static constexpr std::size_t none = 0;     // the original has no address there
    std::size_t data = none;                   // sent to the device
    std::size_t answer_size = none, answer = none; // what comes back
};

std::int32_t Pads::actuate(Driver& driver, View data) {
    if (driver.motors == 0) return not_for_this_device;
    // Size of the profile, size of the values, the values, the profile.
    constexpr std::size_t values = 8;
    const std::uint32_t size = word(data, 4);
    if (size > data.size() || values + size >= data.size()) stop("the motors' profile lies outside of the packet");
    switch (data[values + size]) { // the profile: which motors have a value
    case 1: driver.actuators[0] = data[values] & 1; return 1;
    case 2: driver.actuators[1] = data[values]; return 1;
    case both_motors: // 9 bits without a gap
        driver.actuators[0] = data[values] & 1;
        driver.actuators[1] = static_cast<std::uint8_t>(data[values] >> 1 | data[values + 1] << 7);
        return 1;
    default: return not_for_this_device;
    }
}

std::int32_t Pads::request(std::int32_t socket, std::uint32_t channel, const Transfer& where) {
    if (!links_.has_socket(socket)) return no_such_socket;
    const std::int32_t device = links_.device_of(socket);
    if (device == DeviceLinks::nobody) return socket_without_device;
    Driver& driver = driver_of(device);
    const bool with_pressure = driver.kind == Kind::ds2o;

    constexpr std::uint32_t group_pad = 1, group_buttons = 2, group_motors = 3; // the numbers of libpad2 and libvib
    constexpr std::uint32_t function_profile = 2, function_set = 11, function_state = 12;
    if (channel >> 24 != 1) return not_for_this_device;
    const std::uint32_t group = channel >> 16 & 0xFF, function = channel & 0x3FFF;
    const auto give = [&](std::uint32_t size, View data) {
        if (where.answer == Transfer::none) stop("a question sent as an order: the original writes to address 0");
        put(where.packet, where.answer_size, size);
        std::ranges::copy(data, where.packet.begin() + static_cast<std::ptrdiff_t>(where.answer));
        return data.empty() ? std::int32_t{not_for_this_device} : 1;
    };
    const Profile* profile = profile_of(driver.id, with_pressure);
    switch (group) {
    case group_pad:
        if (function == function_profile) return give(4, words({driver.first_id}));
        if (function == function_state) return give(1, std::array{static_cast<std::uint8_t>(driver.state)});
        return no_such_function;
    case group_buttons:
        if (function != function_profile) return no_such_function;
        return give(4, profile ? View(*profile) : View{});
    case group_motors:
        if (function == function_set) {
            if (where.data == Transfer::none) {
                if (driver.motors == 0) return not_for_this_device;
                stop("an order sent as a question: the original reads from address 0");
            }
            return actuate(driver, where.packet.subspan(where.data));
        }
        if (function != function_profile) return no_such_function;
        if (!profile) return give(1, {});
        if (driver.motors == 0 && driver.id != DualShock2::id_pressure) return give(1, std::array{std::uint8_t{0}});
        return give(1, std::array{both_motors});
    default: return no_such_group;
    }
}

void Pads::socket_call(std::uint32_t function, std::span<std::uint8_t> packet) {
    const auto number = [&](std::size_t at) { return get<std::int32_t>(packet, at); };
    const std::int32_t socket = number(0);
    switch (static_cast<Function>(function)) {
    case Function::create_socket: {
        DeviceLinks::Socket wanted;
        wanted.option = word(packet, 0);
        wanted.kind = number(4);
        wanted.port = number(8);
        wanted.slot = number(12);
        wanted.number = number(16);
        std::copy_n(packet.begin() + 20, wanted.name.size(), wanted.name.begin());
        wanted.report = {word(packet, 40), word(packet, 44)};
        const std::int32_t made = links_.add_socket(wanted);
        if (made != DeviceLinks::nobody && links_.device_of(made) != DeviceLinks::nobody) {
            connected_[static_cast<std::size_t>(made)] = 1;
            copy_connections();
        }
        put(packet, 36, made == DeviceLinks::nobody ? std::int32_t{no_free_socket} : made);
        return;
    }
    case Function::delete_socket:
        // The original does not check the number. Just below 0 it still reads zeros; further away it destroys itself.
        if (socket < -11 || socket >= DeviceLinks::places) stop("socket " + std::to_string(socket) + " to be deleted");
        if (!links_.remove_socket(socket)) {
            put(packet, 4, std::int32_t{no_such_socket});
            return;
        }
        connected_[static_cast<std::size_t>(socket)] = 0;
        copy_connections();
        put(packet, 4, std::int32_t{1});
        return;
    case Function::device_number: {
        const std::int32_t device = links_.device_of(socket);
        put(packet, 4, device == DeviceLinks::nobody ? std::int32_t{no_device} : device);
        return;
    }
    case Function::set_work_address:
        work_address_ = word(packet, 4);
        copy_connections();
        put(packet, 0, std::int32_t{1});
        return;
    case Function::init_socket:
    case Function::reset_socket: { // the pad drivers do nothing for either
        const bool linked = links_.device_of(socket) != DeviceLinks::nobody;
        put(packet, 4, !links_.has_socket(socket) ? no_such_socket : linked ? 1 : std::int32_t{socket_without_device});
        return;
    }
    case Function::device_status: put(packet, 4, std::int32_t{0}); return; // "is not support", says the original
    case Function::send_and_receive: {
        const Transfer where{packet, 16, 12, 144};
        put(packet, 272, request(socket, word(packet, 4), where)); // behind the 144 bytes that libdbc gets back
        return;
    }
    case Function::send: put(packet, 140, request(socket, word(packet, 4), {packet, 12})); return;
    case Function::receive: {
        const Transfer where{packet, Transfer::none, 8, 12};
        put(packet, 140, request(socket, word(packet, 4), where));
        return;
    }
    case Function::socket_of_port: {
        put(packet, 8, std::uint32_t{DeviceLinks::same_port});
        const std::int32_t device = links_.device_in(number(16), number(20));
        const std::int32_t found = links_.socket_of(device);
        const bool alone = found == DeviceLinks::nobody;
        put(packet, 4, device == DeviceLinks::nobody ? no_device : alone ? std::int32_t{no_such_socket} : found);
        return;
    }
    case Function::version: put(packet, 0, std::uint32_t{version}); return;
    }
    unknown(general, function);
}

void Pads::call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size,
                std::uint32_t number) {
    std::size_t at = 0, room = small_packet;
    if (server == large) at = large_at, room = large_packet;
    else if (server == first_quick) at = first_quick_at;
    else if (server == second_quick) at = second_quick_at;
    else if (server != general) unknown(server, function);
    if (sent.size() > room) stop("a packet of " + std::to_string(sent.size()) + " bytes, longer than its buffer");

    // What was not sent is still there from the calls before, and is given back again.
    const auto packet = std::span(packets_).subspan(at);
    std::ranges::copy(sent, packet.begin());
    if (server == general) {
        socket_call(function, packet);
    } else { // one order each, whatever the function's number is
        const auto own = packet.first(room);
        put(own, room - 4, request(get<std::int32_t>(own, 0), word(own, 4), {own, 12}));
    }
    const std::size_t size = std::min<std::size_t>(answer_size, packet.size());
    board_.answer(number, Bytes(packet.begin(), packet.begin() + static_cast<std::ptrdiff_t>(size)));
}

} // namespace services
