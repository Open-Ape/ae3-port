// The pads: what Sony's modules DBCMAN, SIO2D and DS1O or DS2O do together.
//
// DBCMAN connects two lists. The main processor makes sockets ("the pad in port 0"), the drivers offer devices, and
// where the two fit they are linked. From then on the driver copies its report into the socket's memory once per
// picture, and the main processor asks for the rest by calls. SIO2D looks for new pads. One loaded DS1O or DS2O
// serves one pad, so a game loads as many as it wants pads.
#pragma once

#include "dualshock2.h"
#include "service.h"

#include <array>
#include <cstdint>
#include <deque>
#include <string_view>
#include <vector>

namespace services {

// The lists of DBCMAN.
class DeviceLinks {
public:
    static constexpr int places = 16;
    static constexpr std::int32_t nobody = -1;

    enum Option : std::uint32_t { same_kind = 1, same_port = 2, same_number = 4, same_name = 8 };
    struct Socket {
        enum class State { free, waiting, linked } state = State::free;
        std::uint32_t option = 0; // what has to be the same, from Option
        std::int32_t kind = 0, port = 0, slot = 0, number = 0;
        std::array<std::uint8_t, 16> name{};
        std::array<std::uint32_t, 2> report{}; // in main memory: two of them, used in turn
    };
    struct Device {
        enum class State { free, absent, waiting, linked } state = State::free;
        std::int32_t kind = 0, number = 0, port = nobody, slot = nobody; // the name of a pad is empty
    };

    [[nodiscard]] std::int32_t add_socket(const Socket& wanted); // its place or nobody
    bool remove_socket(std::int32_t socket);                     // false: there is none
    [[nodiscard]] std::int32_t add_device(std::int32_t kind, std::int32_t number);
    void device_comes(std::int32_t device, std::int32_t port, std::int32_t slot);
    void device_goes(std::int32_t device);

    [[nodiscard]] bool has_socket(std::int32_t socket) const;
    [[nodiscard]] std::int32_t device_of(std::int32_t socket) const;
    [[nodiscard]] std::int32_t socket_of(std::int32_t device) const;
    [[nodiscard]] std::int32_t device_in(std::int32_t port, std::int32_t slot) const;
    [[nodiscard]] const Socket& socket(std::int32_t place) const {
        return sockets_.at(static_cast<std::size_t>(place));
    }
    [[nodiscard]] const std::array<Device, places>& devices() const { return devices_; }

private:
    struct Link {
        std::int32_t socket = nobody, device = nobody;
    };
    void link(std::int32_t socket, std::int32_t device);
    [[nodiscard]] static bool fit(const Socket& socket, const Device& device);

    std::array<Socket, places> sockets_{};
    std::array<Device, places> devices_{};
    std::array<Link, places> links_{};
};

class Pads final : public Service {
public:
    static constexpr std::uint32_t general = 0x80001300, large = 0x8000131C;
    static constexpr std::uint32_t first_quick = 0x8000131E, second_quick = 0x8000131F;
    static constexpr std::uint16_t version = 0x0310; // libdbc wants 3.1x

    enum class Function : std::uint32_t {
        create_socket = 0x80001301,
        delete_socket = 0x80001302,
        device_number = 0x80001303,
        set_work_address = 0x80001304,
        init_socket = 0x80001315,
        reset_socket = 0x80001316,
        device_status = 0x80001317,
        send_and_receive = 0x80001318,
        send = 0x80001319,
        receive = 0x8000131A,
        socket_of_port = 0x8000131D,
        version = 0x80001363
    };
    enum Error : std::int32_t {
        not_for_this_device = -1,
        no_such_group = -2,
        no_such_function = -3,
        no_device = -12,
        no_free_socket = -21,
        no_such_socket = -22,
        socket_without_device = -23
    };
    // The first byte of a report, and what `state` in a request gives.
    enum class State : std::uint8_t { starting = 0, stable = 1, no_answer = 3 };

    explicit Pads(Board& board);

    // The modules may come in the game's order: sio2man, dbcman, sio2d, then a driver for each pad. Other names are
    // ignored.
    void loaded(std::string_view module);

    [[nodiscard]] std::vector<std::uint32_t> servers() const override;
    void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size,
              std::uint32_t number) override;

    static constexpr unsigned ports = 2;

private:
    enum class Kind { ds1o, ds2o };
    enum class Step { // of the conversation with a new pad, one command per picture
        open_settings,
        ask_model,
        set_digital,
        ask_motors,
        ask_combinations,
        ask_modes,
        set_analog,
        assign_motors,
        ask_pressures,
        choose_pressures,
        reference_voltages,
        ask_pressures_again,
        close_settings,
        first_report
    };
    enum class Outcome { goes_on, done, lost };

    struct Driver {
        Kind kind;
        std::int32_t device; // in links_
        bool busy = false;   // it has a pad
        enum class Phase { setup, reports, leaving } phase = Phase::setup;
        Step step = Step::open_settings;
        State state = State::starting;
        std::int32_t port = 0, slot = 0;
        std::uint8_t id = 0, first_id = 0, tries = 0, index = 0;
        std::uint8_t model = 0, modes = 0, analog_now = 0, motors = 0, combinations = 0;
        std::uint8_t digital_found = 0, analog_found = 0;
        std::array<std::uint16_t, 4> mode_ids{};
        std::size_t report_size = 0;
        bool connected = false;
        std::uint32_t answered = 0;            // the last exchange
        std::array<std::uint8_t, 8> actuators{}; // small, large, zeros
        std::array<std::uint8_t, 64> report{};
        std::uint32_t pictures = 0;
        std::array<std::uint8_t, 128> packet{}; // stays when a pad goes: the next one's first copy shows it
    };
    struct Port {
        DualShock2 controller;
        std::uint8_t id = 0;
        Driver* driver = nullptr;
        bool small = false; // as the world outside was told
        std::uint8_t large = 0;
    };

    // The line to the controllers.
    bool exchange(std::int32_t port, View sent, std::span<std::uint8_t> answer);
    bool exchange(Driver& driver, View sent, std::span<std::uint8_t> answer);
    bool setting(Driver& driver, DualShock2::Command command, View data, std::array<std::uint8_t, 9>& answer);
    bool setting(Driver& driver, DualShock2::Command command, View data);

    // SIO2D.
    void blank_begins(std::uint64_t cycle);
    void blank_ends(std::uint64_t cycle);
    bool look_for_pad(unsigned port); // true: a driver has a new pad
    void take(Driver& driver, unsigned port);

    // DS1O and DS2O.
    void add_driver(Kind kind);
    void picture(Driver& driver);
    [[nodiscard]] Outcome setup(Driver& driver);
    [[nodiscard]] Outcome setup_step(Driver& driver);
    [[nodiscard]] Outcome open_settings(Driver& driver);
    [[nodiscard]] Outcome set_analog(Driver& driver);
    [[nodiscard]] Outcome poll(Driver& driver);
    void send_report(Driver& driver);
    void leave(Driver& driver);

    // DBCMAN.
    void copy_connections();
    void socket_call(std::uint32_t function, std::span<std::uint8_t> packet);
    struct Transfer; // where size and data of a request lie in the packet
    [[nodiscard]] std::int32_t request(std::int32_t socket, std::uint32_t channel, const Transfer& where);
    [[nodiscard]] static std::int32_t actuate(Driver& driver, View data);
    [[nodiscard]] Driver& driver_of(std::int32_t device);

    Board& board_;
    bool dbcman_ = false, sio2d_ = false;
    DeviceLinks links_;
    std::array<std::uint32_t, DeviceLinks::places> connected_{}; // by socket; the main processor has a copy of it
    std::uint32_t work_address_ = 0;                            // of that copy
    std::vector<std::uint8_t> packets_; // the four services' buffers, one behind the other as in the original
    std::deque<Driver> drivers_;        // a deque: they are pointed to
    std::array<Port, ports> port_;
    std::uint32_t looked_ = 0; // pictures since SIO2D began
};

} // namespace services
