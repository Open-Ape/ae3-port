// usage: compare_pads <folder with sio2man.irx dbcman.irx sio2d.irx ds1o.irx ds2o.irx> [seeds] [first seed]
//
// The pads next to the original modules: ps2xIOP runs those, with its own controller on its serial port. Both sides
// get the same calls and the same pads at the same time, and after each step everything that reached the main
// processor has to be the same, in the same order: copies with address and content, answers, and what the motors do.
//
// Two places in a copied table hold addresses inside the original's memory, and 15 bytes hold what happened to lie on
// its stack. They are left out: bytes 84..87, 124..127 and 97..111 of a copy to the work address.
#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"

#include "board.h"
#include "pads.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>

namespace {

using services::Bytes;
using Event = ae3::SecondProcessor::Event;

constexpr std::uint32_t answer_address = 0x200000, send_address = 0x100000, work_address = 0x300000;

struct Seen {
    std::uint32_t address; // 0 for an answer
    Bytes data;
    bool operator==(const Seen&) const = default;
};
struct Motors {
    unsigned small = 0, large = 0;
    bool operator==(const Motors&) const = default;
};

class Original final : public ps2x::iop::IopHost {
public:
    explicit Original(std::string folder) : memory(8u << 20), folder_(std::move(folder)) {}

    std::vector<std::uint8_t> memory;
    std::array<ae3::Pad, 2> pads{};
    std::array<Motors, 2> motors{};
    std::vector<Seen> seen;
    std::uint64_t polls = 0;

    bool readGuest(std::uint32_t address, void* to, std::size_t size) const override {
        std::memcpy(to, &memory.at(address), size);
        return true;
    }
    bool writeGuest(std::uint32_t address, const void* from, std::size_t size) override {
        const auto* bytes = static_cast<const std::uint8_t*>(from);
        seen.push_back({address == answer_address ? 0 : address, Bytes(bytes, bytes + size)});
        return true;
    }
    bool zeroGuest(std::uint32_t, std::size_t) override { return true; }
    bool normalizeGuestAddress(std::uint32_t address, std::uint32_t& result) const override {
        result = address;
        return true;
    }
    std::uint32_t allocateIopHandle(ps2x::iop::IopHandleKind) override { return 0; }
    std::uint32_t allocateGuest(std::uint32_t, std::uint32_t) override { return 0; }
    void freeGuest(std::uint32_t) override {}
    void audioCommand(std::uint32_t, std::uint32_t, ps2x::iop::GuestBuffer, ps2x::iop::GuestBuffer) override {}
    std::string hostPath(ps2x::iop::HostPathKind) const override { return {}; }
    std::string translateGuestPath(std::string_view path) const override { return std::string(path); }
    std::uint64_t openHostFile(std::string_view path) override {
        std::ifstream file(folder_ + '/' + std::string(path), std::ios::binary);
        if (!file) return 0;
        files_[++handles_] = {std::istreambuf_iterator<char>(file), {}};
        return handles_;
    }
    bool hostFileSize(std::uint64_t handle, std::uint64_t& size) const override {
        size = files_.at(handle).size();
        return true;
    }
    bool readHostFile(std::uint64_t handle, std::uint64_t offset, void* to, std::size_t size,
                      std::size_t& read) override {
        const auto& file = files_.at(handle);
        read = offset < file.size() ? std::min<std::size_t>(size, file.size() - offset) : 0;
        if (read) std::memcpy(to, &file[offset], read);
        return true;
    }
    void closeHostFile(std::uint64_t handle) override { files_.erase(handle); }
    std::int32_t memoryCard(const ps2x::iop::MemoryCardRequest&) override { return 0; }
    bool hasGuestFunction(std::uint32_t) const override { return false; }
    bool invokeGuestFunction(std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t*) override { return false; }
    void log(ps2x::iop::LogLevel level, std::string_view text) override {
        if (level < ps2x::iop::LogLevel::Warning) return;
        std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    }
    bool readPad(std::uint32_t port, ps2x::iop::PadInputState& state) override {
        const ae3::Pad& pad = pads.at(port);
        ++polls;
        state.connected = pad.connected;
        state.buttons = pad.buttons;
        state.rightX = pad.sticks[0];
        state.rightY = pad.sticks[1];
        state.leftX = pad.sticks[2];
        state.leftY = pad.sticks[3];
        std::copy(std::begin(pad.pressure), std::end(pad.pressure), state.pressure.begin());
        return pad.connected;
    }
    void padVibration(std::uint32_t port, std::uint8_t small, std::uint8_t large) override {
        motors.at(port) = {small, large};
    }

private:
    std::string folder_;
    std::map<std::uint64_t, Bytes> files_;
    std::uint64_t handles_ = 0;
};

class Ours final : public ae3::Outside {
public:
    std::array<ae3::Pad, 2> pads{};
    std::array<Motors, 2> motors{};
    std::uint64_t polls = 0;

    std::uint32_t disc_sectors() override { return 0; }
    bool read_disc(std::uint32_t, std::uint32_t, std::uint8_t*) override { return false; }
    ae3::Pad pad(unsigned port) override {
        ++polls;
        return pads.at(port);
    }
    void rumble(unsigned port, bool small, std::uint8_t large) override { motors.at(port) = {small, large}; }
    ae3::DateTime now() override { return {}; }
    std::string card_folder(unsigned) override { return {}; }
};

struct Count {
    std::uint64_t steps = 0, calls = 0, copies = 0, tables = 0, answers = 0, polls = 0, differences = 0;
    std::map<std::string, std::uint64_t> kinds;
};

class Session {
public:
    Session(const std::string& folder, unsigned seed, Count& count)
        : original_(folder), iop_(original_), board_(outside_), pads_(board_), random_(seed), seed_(seed),
          count_(count) {}

    void run();

private:
    std::uint32_t any() { return static_cast<std::uint32_t>(random_()); }
    std::uint32_t below(std::uint32_t end) { return any() % end; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }

    void load(const char* name) {
        const std::string file = std::string(name) + ".irx";
        if (iop_.loadModule(file).moduleId <= 0) throw std::runtime_error("cannot load " + file);
        pads_.loaded(name);
        note(name);
        check(name);
    }
    void wait(std::uint64_t cycles) {
        now_ += cycles;
        // ps2xIOP's clock also goes on during calls and loads, so it may be a little ahead.
        const std::uint64_t theirs = iop_.debugSnapshot().emulatorCycles;
        if (now_ > theirs) iop_.runEeCycles((now_ - theirs) * 8);
        board_.run_to(now_);
        check("time");
    }
    void frame() { wait(board_.timing().picture); }

    void call(std::uint32_t server, std::uint32_t function, const Bytes& sent, std::uint32_t answer_size,
              const char* what) {
        ps2x::iop::RpcRequest request;
        request.sid = server;
        request.function = function;
        request.send = {send_address, static_cast<std::uint32_t>(sent.size())};
        request.receive = {answer_address, answer_size};
        std::copy(sent.begin(), sent.end(), original_.memory.begin() + send_address);
        if (!iop_.handleRpc(request).handled) throw std::runtime_error("the call was not taken");
        board_.expect(++number_, answer_size);
        pads_.call(server, function, sent, answer_size, number_);
        ++count_.calls;
        ++count_.kinds[what];
        last_answer_size_ = answer_size;
        check(what);
    }
    void general(services::Pads::Function function, Bytes sent, const char* what, std::uint32_t needed = 144) {
        // A shorter packet leaves the end of the one before in the buffer, and the answer shows it.
        if (needed < 144 && chance(20)) sent.resize(needed + below(144 - needed));
        call(services::Pads::general, static_cast<std::uint32_t>(function), sent, chance(90) ? 144 : below(145), what);
    }

    void note(const std::string& what) {
        history_.push_back(what);
        if (history_.size() > 12) history_.erase(history_.begin());
    }
    void check(const char* what);
    void change_pads();
    void any_call();
    void create(std::uint32_t option, std::int32_t port);
    std::uint32_t channel();
    Bytes transfer(std::int32_t socket, std::uint32_t where);
    std::int32_t socket() { return static_cast<std::int32_t>(chance(90) ? below(4) : any()); }

    Original original_;
    ps2x::iop::IopSubsystem iop_;
    Ours outside_;
    services::ClockBoard board_;
    services::Pads pads_;
    std::mt19937 random_;
    unsigned seed_;
    Count& count_;
    std::uint64_t now_ = 0;
    std::uint32_t number_ = 0;
    std::uint32_t table_ = 0;
    std::uint32_t last_answer_size_ = 0;
    std::vector<std::string> history_;
    bool broken_ = false;
};

void print(const char* who, const Seen& seen) {
    std::printf("    %s %08x:", who, seen.address);
    for (std::size_t i = 0; i < std::min<std::size_t>(seen.data.size(), 160); ++i)
        std::printf("%s%02x", i % 4 ? "" : " ", seen.data[i]);
    std::printf("\n");
}

void Session::check(const char* what) {
    ++count_.steps;
    std::vector<Seen> ours;
    for (Event& event : board_.take_events())
        ours.push_back({event.kind == Event::Kind::answer ? 0 : event.address, std::move(event.data)});
    std::vector<Seen> theirs = std::exchange(original_.seen, {});
    if (last_answer_size_ == 0) // then the original copies nothing
        std::erase_if(ours, [](const Seen& seen) { return seen.address == 0; });
    const auto clean = [&](std::vector<Seen>& list) {
        for (Seen& seen : list) {
            if (table_ == 0 || seen.address != table_ || seen.data.size() != 128) continue;
            for (const auto& [begin, end] : {std::pair{84, 88}, std::pair{97, 112}, std::pair{124, 128}})
                std::fill(seen.data.begin() + begin, seen.data.begin() + end, std::uint8_t{0});
        }
    };
    clean(ours);
    clean(theirs);
    for (const Seen& seen : theirs)
        ++(seen.address == 0 ? count_.answers : seen.address == table_ ? count_.tables : count_.copies);
    bool motors = true;
    for (unsigned port = 0; port < 2; ++port)
        if (original_.pads[port].connected && outside_.motors[port] != original_.motors[port]) motors = false;
    if (ours == theirs && (motors || broken_)) return;
    ++count_.differences;
    broken_ = true;
    if (count_.differences > 6) return;
    std::printf("seed %u, %s, cycle %llu, motors %s\n  before:", seed_, what, static_cast<unsigned long long>(now_),
                motors ? "equal" : "differ");
    for (const std::string& step : history_) std::printf(" %s;", step.c_str());
    std::printf("\n");
    for (const Seen& seen : theirs) print("original", seen);
    for (const Seen& seen : ours) print("ours    ", seen);
}

void Session::change_pads() {
    for (unsigned port = 0; port < 2; ++port) {
        ae3::Pad& pad = outside_.pads[port];
        if (chance(pad.connected ? 1 : 4)) {
            pad.connected = !pad.connected;
            note(std::string(pad.connected ? "plug " : "unplug ") + std::to_string(port));
            // Without power nothing shakes. ps2xIOP says so only when the next pad has answered.
            outside_.motors[port] = original_.motors[port] = {};
        }
        if (chance(30)) pad.buttons = static_cast<std::uint16_t>(any() & any());
        if (chance(30)) for (std::uint8_t& stick : pad.sticks) stick = static_cast<std::uint8_t>(any());
        if (chance(40))
            for (std::uint8_t& value : pad.pressure) value = static_cast<std::uint8_t>(chance(50) ? 0 : any());
    }
    original_.pads = outside_.pads;
}

std::uint32_t Session::channel() {
    static constexpr std::uint32_t good[]{0x01010002, 0x0101000C, 0x01020002, 0x01030002, 0x0103000B};
    if (chance(85)) return good[below(5)];
    return (chance(80) ? 1 : below(4)) << 24 | below(5) << 16 | (chance(50) ? below(16) : below(4) << 14 | 2);
}

// A request as libdbc makes it. `where` is the place of its data.
Bytes Session::transfer(std::int32_t socket, std::uint32_t where) {
    Bytes sent(144);
    for (std::uint8_t& byte : sent) byte = static_cast<std::uint8_t>(any());
    services::put(sent, 0, socket);
    services::put(sent, 4, channel());
    services::put(sent, 8, 40u);
    if (where) {
        const std::uint32_t size = chance(80) ? 2 : below(60);
        services::put(sent, where, 1u);
        services::put(sent, where + 4, size);
        sent[where + 8 + size] = static_cast<std::uint8_t>(chance(80) ? 3 : below(5));
    }
    return sent;
}

void Session::create(std::uint32_t option, std::int32_t port) {
    Bytes sent(144);
    services::put(sent, 0, option);
    services::put(sent, 4, chance(95) ? 1u : below(3));
    services::put(sent, 8, port);
    services::put(sent, 12, chance(97) ? 0u : 1u);
    services::put(sent, 16, chance(97) ? 0u : 1u);
    if (chance(3)) sent[20] = 'x';
    const std::uint32_t buffer = 0x400000 + below(64) * 0x100;
    services::put(sent, 40, buffer);
    services::put(sent, 44, buffer + 0x80);
    general(services::Pads::Function::create_socket, sent, "create");
}

void Session::any_call() {
    using Function = services::Pads::Function;
    Bytes sent(144);
    services::put(sent, 0, socket());
    // What the port stops at is not asked: an order as a question and the other way round.
    const auto sensible = [](const Bytes& packet, bool order) {
        const std::uint32_t channel = services::word(packet, 4);
        return ((channel >> 16 & 0xFF) == 3 && (channel & 0x3FFF) == 11) == order;
    };
    switch (below(14)) {
    case 0: if (chance(40)) create(chance(80) ? 3 : below(16), static_cast<std::int32_t>(below(2))); break;
    case 1:
        if (!chance(20)) break;
        services::put(sent, 0, chance(80) ? below(4) : below(27) - 11);
        note("delete");
        general(Function::delete_socket, sent, "delete", 4);
        break;
    case 2: general(Function::device_number, sent, "device number", 4); break;
    case 3:
        if (!chance(20)) break;
        table_ = chance(90) ? work_address : 0;
        services::put(sent, 4, table_);
        general(Function::set_work_address, sent, "work address", 8);
        break;
    case 4: general(chance(50) ? Function::init_socket : Function::reset_socket, sent, "init or reset", 4); break;
    case 5: general(Function::device_status, sent, "status", 4); break;
    case 6:
        services::put(sent, 16, below(3));
        services::put(sent, 20, chance(90) ? 0u : 1u);
        general(Function::socket_of_port, sent, "socket of port", 4);
        break;
    case 7: general(Function::version, sent, "version", 4); break;
    case 8: general(Function::send_and_receive, transfer(socket(), 16), "send and receive"); break;
    case 9: case 10:
        sent = transfer(socket(), 0);
        if (sensible(sent, false)) general(Function::receive, sent, "receive");
        break;
    case 11:
        sent = transfer(socket(), 12);
        if (sensible(sent, true)) general(Function::send, sent, "send");
        break;
    default: {
        sent = transfer(socket(), 12);
        if (!sensible(sent, true)) break;
        const std::uint32_t quick = below(2);
        if (chance(80)) {
            call(services::Pads::first_quick + quick, quick, sent, 144, "send quickly");
        } else {
            sent.resize(8336);
            call(services::Pads::large, services::Pads::large, sent, 8336, "send much");
        }
    }
    }
}

void Session::run() {
    using Function = services::Pads::Function;
    wait(300000);
    for (unsigned port = 0; port < 2; ++port) outside_.pads[port].connected = chance(75);
    original_.pads = outside_.pads;
    for (const char* name : {"sio2man", "dbcman", "sio2d"}) load(name);
    const unsigned kind = seed_ % 5; // 0 and 1: as the game does it
    const char* drivers[]{kind == 2 || kind == 4 ? "ds2o" : "ds1o", kind == 2 || kind == 3 ? "ds2o" : "ds1o"};
    if (chance(20)) wait(below(80) * board_.timing().picture);
    load(drivers[0]);
    if (!chance(15)) load(drivers[1]);
    if (chance(70)) { // the start of libdbc and libpad2
        for (std::uint32_t i = below(150); i; --i) frame();
        Bytes sent(144);
        general(Function::version, sent, "version");
        table_ = work_address;
        services::put(sent, 4, table_);
        general(Function::set_work_address, sent, "work address");
        for (std::int32_t port = 0; port < 2; ++port) create(3, port);
    }
    for (int i = 0; i < 1500; ++i) {
        change_pads();
        frame();
        if (below(6000) == 0) load(chance(50) ? "ds1o" : "ds2o"); // one more, at any time
        for (std::uint32_t k = below(4); k; --k) any_call();
    }
    count_.polls += original_.polls;
    if (original_.polls != outside_.polls) {
        ++count_.differences;
        std::printf("seed %u: the original asked the pads %llu times, ours %llu times\n", seed_,
                    static_cast<unsigned long long>(original_.polls), static_cast<unsigned long long>(outside_.polls));
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: compare_pads <folder with the modules> [seeds] [first seed]\n");
        return 2;
    }
    const unsigned seeds = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 20;
    const unsigned first = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 0;
    Count count;
    for (unsigned seed = first; seed < first + seeds; ++seed) {
        try {
            Session(argv[1], seed, count).run();
        } catch (const std::exception& e) {
            std::printf("seed %u stopped: %s\n", seed, e.what());
            ++count.differences;
        }
    }
    const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
    std::printf("%u seeds, %llu steps, %llu calls, %llu answers, %llu report copies, %llu table copies, "
                "%llu commands to pads\n",
                seeds, number(count.steps), number(count.calls), number(count.answers), number(count.copies),
                number(count.tables), number(count.polls));
    for (const auto& [what, calls] : count.kinds) std::printf("  %-18s %llu\n", what.c_str(), number(calls));
    std::printf("%llu differences\n", number(count.differences));
    return count.differences ? 1 : 0;
}
