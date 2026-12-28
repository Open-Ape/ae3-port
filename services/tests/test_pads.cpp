// The pads without anything from the disc: the calls and the reading of the reports are done here as libdbc, libpad2
// and libvib do them.
#include "check.h"

#include "board.h"
#include "pads.h"

#include <array>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <utility>

namespace {

using services::Bytes;
using services::Pads;
using Event = ae3::SecondProcessor::Event;
using Function = Pads::Function;

constexpr std::uint32_t work_address = 0x300000, reports_at = 0x400000;
constexpr std::uint32_t ask_state = 0x0101000C, ask_id = 0x01010002, ask_buttons = 0x01020002, ask_motors = 0x01030002;
constexpr std::uint32_t set_motors = 0x0103000B;
constexpr int setup_pictures = 40; // more than any driver needs for a new pad

class World final : public ae3::Outside {
public:
    std::array<ae3::Pad, 2> pads{};
    std::vector<std::string> rumbles;

    std::uint32_t disc_sectors() override { return 0; }
    bool read_disc(std::uint32_t, std::uint32_t, std::uint8_t*) override { return false; }
    ae3::Pad pad(unsigned port) override { return pads.at(port); }
    void rumble(unsigned port, bool small, std::uint8_t large) override {
        rumbles.push_back(std::to_string(port) + (small ? " on " : " off ") + std::to_string(large));
    }
    ae3::DateTime now() override { return {}; }
    std::string card_folder(unsigned) override { return {}; }
};

// The main processor and the drivers of a console.
struct Console {
    World world;
    services::ClockBoard board;
    Pads pads{board};
    std::map<std::uint32_t, Bytes> memory; // the last copy to each address
    std::vector<Event> copies;
    std::uint32_t calls = 0;

    explicit Console(const char* driver = "ds1o", int drivers = 2, services::Timing times = {}) : board(world, times) {
        for (ae3::Pad& pad : world.pads) pad.connected = true;
        for (const char* module : {"sio2man", "dbcman", "sio2d"}) pads.loaded(module);
        for (int i = 0; i < drivers; ++i) pads.loaded(driver);
    }

    Bytes call(Function function, const Bytes& sent, std::uint32_t server = Pads::general) {
        board.expect(++calls, 144);
        pads.call(server, static_cast<std::uint32_t>(function), sent, 144, calls);
        Bytes answer;
        for (Event& event : board.take_events()) {
            if (event.kind == Event::Kind::answer) answer = std::move(event.data);
            else keep(std::move(event));
        }
        CHECK(answer.size() == 144);
        return answer;
    }
    void keep(Event event) {
        memory[event.address] = event.data;
        copies.push_back(std::move(event));
    }
    void pictures(int count) {
        for (; count > 0; --count) {
            board.run_to(board.now() + board.timing().picture);
            for (Event& event : board.take_events()) keep(std::move(event));
        }
    }

    void start_library() {
        Bytes sent(144);
        CHECK(services::word(call(Function::version, sent), 0) >> 4 == 0x31);
        services::put(sent, 4, work_address);
        CHECK(services::word(call(Function::set_work_address, sent), 0) == 1);
    }
    static std::uint32_t buffer(std::int32_t port) { return reports_at + static_cast<std::uint32_t>(port) * 0x100; }
    std::int32_t create(std::int32_t port) {
        Bytes sent(144);
        const std::array<std::int32_t, 4> what{3, 1, port, 0}; // the same kind and port
        for (std::size_t i = 0; i < what.size(); ++i) services::put(sent, i * 4, what[i]);
        services::put(sent, 40, buffer(port));
        services::put(sent, 44, buffer(port) + 0x80);
        return services::get<std::int32_t>(call(Function::create_socket, sent), 36);
    }
    std::int32_t simple(Function function, std::int32_t socket) {
        Bytes sent(144);
        services::put(sent, 0, socket);
        return services::get<std::int32_t>(call(function, sent), 4);
    }
    // The result, and the data if it went well.
    std::pair<std::int32_t, Bytes> ask(std::int32_t socket, std::uint32_t channel) {
        Bytes sent(144);
        services::put(sent, 0, socket);
        services::put(sent, 4, channel);
        const Bytes answer = call(Function::receive, sent);
        const std::uint32_t size = services::word(answer, 8);
        CHECK(size <= 128);
        return {services::get<std::int32_t>(answer, 140), Bytes(answer.begin() + 12, answer.begin() + 12 + size)};
    }
    static Bytes motors(std::int32_t socket, bool small, std::uint8_t large) { // sceVibSetActParam
        Bytes sent(144);
        services::put(sent, 0, socket);
        services::put(sent, 4, set_motors);
        services::put(sent, 8, 40u);
        services::put(sent, 12, 1u);
        services::put(sent, 16, 2u);
        sent[20] = static_cast<std::uint8_t>(large << 1 | (small ? 1 : 0));
        sent[21] = static_cast<std::uint8_t>(large >> 7);
        sent[22] = 3;
        return sent;
    }
    void shake(std::int32_t socket, bool small, std::uint8_t large, std::uint32_t server = Pads::first_quick) {
        call(server == Pads::general ? Function::send : Function{0}, motors(socket, small, large), server);
    }
    // The newer of the two reports, as scePad2GetSide chooses.
    const Bytes& report(std::int32_t port) {
        const Bytes& first = memory[buffer(port)];
        const Bytes& second = memory[buffer(port) + 0x80];
        CHECK(first.size() == 128 && second.size() == 128);
        return services::word(first, 124) < services::word(second, 124) ? second : first;
    }
    std::uint32_t connection(std::int32_t socket) {
        return services::word(memory[work_address], static_cast<std::size_t>(socket) * 4);
    }
};

void services_exist_with_dbcman() {
    World world;
    services::ClockBoard board(world);
    Pads pads(board);
    pads.loaded("sio2man");
    CHECK(pads.servers().empty());
    pads.loaded("dbcman");
    CHECK((pads.servers() == std::vector<std::uint32_t>{0x80001300, 0x8000131C, 0x8000131E, 0x8000131F}));
}

void drivers_need_the_others() {
    World world;
    services::ClockBoard board(world);
    Pads pads(board);
    bool stopped = false;
    try {
        pads.loaded("ds1o");
    } catch (const std::runtime_error&) {
        stopped = true;
    }
    CHECK(stopped);
}

void two_pads_as_in_the_game() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0 && console.create(1) == 1);
    CHECK(console.simple(Function::device_number, 0) == Pads::no_device); // still being asked for its modes
    CHECK(console.connection(0) == 0);
    console.pictures(setup_pictures);
    CHECK(console.connection(0) == 1 && console.connection(1) == 1);
    CHECK(console.simple(Function::device_number, 0) == 0 && console.simple(Function::device_number, 1) == 1);

    console.world.pads[1].buttons = 0x4001; // Cross and Select
    console.world.pads[1].sticks[0] = 7;
    console.pictures(1);
    const Bytes& report = console.report(1);
    CHECK(report[0] == 1 && report[1] == 10 && report[2] == 6 && report[3] == 4 && services::word(report, 4) == 1);
    CHECK(report[28] == 0xFE && report[29] == 0xBF && report[30] == 7 && report[31] == 128);
    CHECK((Bytes(report.begin() + 34, report.begin() + 38) == Bytes{0xFF, 0xFF, 0x0F, 0})); // sticks, no pressures
    CHECK(console.report(0)[28] == 0xFF);
}

void reports_take_turns_and_count() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    const std::uint32_t before = services::word(console.report(0), 124);
    console.copies.clear();
    console.pictures(4);
    CHECK(console.copies.size() == 4); // one per picture; the other pad has no socket
    for (std::uint32_t i = 0; i < 4; ++i) {
        const std::uint32_t count = before + 1 + i;
        CHECK(services::word(console.copies[i].data, 124) == count);
        CHECK(console.copies[i].address == Console::buffer(0) + count % 2 * 0x80);
    }
}

// The pads are asked once in a picture, and a European console has 50 of them in a second.
void reports_follow_the_picture() {
    for (const auto& [picture, in_a_second] : {std::pair{services::second * 1001 / 60000, 59u}, std::pair{services::second / 50, 50u}}) {
        services::Timing times;
        times.picture = picture;
        Console console("ds1o", 1, times);
        console.start_library();
        CHECK(console.create(0) == 0);
        console.pictures(setup_pictures);
        const std::uint32_t before = services::word(console.report(0), 124);
        console.copies.clear();
        console.board.run_to(console.board.now() + services::second);
        for (Event& event : console.board.take_events()) console.keep(std::move(event));
        CHECK(console.copies.size() == in_a_second && services::word(console.report(0), 124) == before + in_a_second);
        CHECK(console.copies.back().cycle % picture == 0);
    }
}

void pressures_with_ds2o() {
    Console console("ds2o");
    console.start_library();
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    ae3::Pad& pad = console.world.pads[0];
    pad.buttons = 0x4020;   // Cross and Right
    pad.pressure[0] = 200;  // Right
    pad.pressure[7] = 55;   // Square, which is not pressed
    console.pictures(1);
    const Bytes& report = console.report(0);
    CHECK(report[0] == 1 && report[2] == 18 && report[1] == 22);
    CHECK(report[34] == 200 && report[35] == 0);
    CHECK(report[40] == 1 && report[41] == 0); // pressed is at least 1, and not pressed is 0
    CHECK((Bytes(report.begin() + 46, report.begin() + 50) == Bytes{0xFF, 0xFF, 0xFF, 0xFF}));
    CHECK((console.ask(0, ask_id).second == Bytes{0x79, 0, 0, 0}));
}

void questions() {
    Console console;
    console.start_library();
    CHECK(console.ask(0, ask_state).first == Pads::no_such_socket);
    CHECK(console.create(0) == 0);
    CHECK(console.ask(0, ask_state).first == Pads::socket_without_device);
    console.pictures(setup_pictures);
    CHECK((console.ask(0, ask_state) == std::pair{1, Bytes{1}}));
    CHECK((console.ask(0, ask_id) == std::pair{1, Bytes{0x73, 0, 0, 0}}));
    CHECK((console.ask(0, ask_buttons) == std::pair{1, Bytes{0xFF, 0xFF, 0x0F, 0}}));
    CHECK((console.ask(0, ask_motors) == std::pair{1, Bytes{3}}));
    CHECK(console.ask(0, 0x02010002).first == Pads::not_for_this_device);
    CHECK(console.ask(0, 0x01040002).first == Pads::no_such_group);
    CHECK(console.ask(0, 0x01010003).first == Pads::no_such_function);
    CHECK(console.simple(Function::init_socket, 0) == 1 && console.simple(Function::device_status, 0) == 0);
}

void motors_shake_and_stop() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0 && console.create(1) == 1);
    console.pictures(setup_pictures);
    CHECK(console.world.rumbles.empty());
    console.shake(0, true, 200);
    CHECK(console.world.rumbles.empty()); // it goes with the next report
    console.pictures(3);
    CHECK(console.world.rumbles == std::vector<std::string>{"0 on 200"});
    console.shake(1, false, 90, Pads::second_quick);
    console.shake(0, false, 0, Pads::general);
    console.pictures(1);
    CHECK((console.world.rumbles == std::vector<std::string>{"0 on 200", "0 off 0", "1 off 90"}));
    console.world.pads[1].connected = false;
    console.pictures(1);
    CHECK(console.world.rumbles.back() == "1 off 0");
}

void unplugged_and_plugged_in() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    console.world.pads[0].connected = false;
    console.pictures(1);
    CHECK(console.report(0)[0] == 3); // no answer, but still connected
    console.pictures(8);
    CHECK(console.connection(0) == 1);
    console.pictures(2); // ten times without an answer, then the driver gives up
    CHECK(console.connection(0) == 0);
    CHECK(console.simple(Function::device_number, 0) == Pads::no_device);
    console.copies.clear();
    console.pictures(100);
    CHECK(console.copies.empty());
    console.world.pads[0].connected = true;
    console.pictures(60 + setup_pictures); // it is looked for once a second
    CHECK(console.connection(0) == 1 && console.report(0)[0] == 1);
}

void short_dropout_is_survived() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    const std::size_t copies = console.copies.size();
    console.world.pads[0].connected = false;
    console.pictures(3);
    console.world.pads[0].connected = true; // it lost its settings and comes back as a digital pad: found anew
    console.pictures(2);
    CHECK(console.connection(0) == 0);
    console.pictures(60 + setup_pictures);
    CHECK(console.connection(0) == 1 && console.report(0)[2] == 6 && console.copies.size() > copies);
}

void only_the_second_port() {
    Console console("ds1o", 0);
    console.world.pads[0].connected = false;
    console.pads.loaded("ds1o");
    console.pads.loaded("ds1o");
    console.start_library();
    CHECK(console.create(0) == 0 && console.create(1) == 1);
    console.pictures(setup_pictures);
    CHECK(console.connection(0) == 0 && console.connection(1) == 1);
    Bytes sent(144);
    services::put(sent, 16, 1u);
    CHECK(services::get<std::int32_t>(console.call(Function::socket_of_port, sent), 4) == 1);
    services::put(sent, 16, 0u);
    CHECK(services::get<std::int32_t>(console.call(Function::socket_of_port, sent), 4) == Pads::no_device);
}

void sockets_deleted_and_used_up() {
    Console console;
    console.start_library();
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    CHECK(console.simple(Function::delete_socket, 0) == 1 && console.connection(0) == 0);
    CHECK(console.simple(Function::delete_socket, 0) == Pads::no_such_socket);
    console.copies.clear();
    console.pictures(3);
    CHECK(console.copies.empty());
    CHECK(console.create(0) == 0 && console.connection(0) == 1); // linked at once
    for (std::int32_t i = 1; i < 16; ++i) CHECK(console.create(1) == i);
    CHECK(console.create(1) == Pads::no_free_socket);
    CHECK(console.connection(1) == 1 && console.connection(2) == 0); // the first one that waited has the pad
}

void unknown_function_stops() {
    Console console;
    std::string message;
    try {
        console.call(Function{0x80001305}, Bytes(144));
    } catch (const std::runtime_error& e) {
        message = e.what();
    }
    CHECK(message.find("80001300") != std::string::npos && message.find("80001305") != std::string::npos);
}

void order_sent_as_question_stops() {
    Console console;
    CHECK(console.create(0) == 0);
    console.pictures(setup_pictures);
    bool stopped = false;
    try {
        (void)console.ask(0, set_motors);
    } catch (const std::runtime_error&) {
        stopped = true;
    }
    CHECK(stopped);
}

} // namespace

int main() {
    const std::pair<const char*, std::function<void()>> tests[]{
        {"services exist with dbcman", services_exist_with_dbcman},
        {"drivers need the others", drivers_need_the_others},
        {"two pads as in the game", two_pads_as_in_the_game},
        {"reports take turns and count", reports_take_turns_and_count},
        {"reports follow the picture", reports_follow_the_picture},
        {"pressures with ds2o", pressures_with_ds2o},
        {"questions", questions},
        {"motors shake and stop", motors_shake_and_stop},
        {"unplugged and plugged in", unplugged_and_plugged_in},
        {"a short dropout is survived", short_dropout_is_survived},
        {"only the second port", only_the_second_port},
        {"sockets deleted and used up", sockets_deleted_and_used_up},
        {"an unknown function stops", unknown_function_stops},
        {"an order sent as a question stops", order_sent_as_question_stops},
    };
    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
        } catch (const std::exception& e) {
            ++failed;
            std::printf("%s: %s\n", name, e.what());
        }
    }
    std::printf("%zu tests, %d failed\n", std::size(tests), failed);
    return failed != 0;
}
