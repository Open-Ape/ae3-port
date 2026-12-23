// usage: PS2X_IOP_RECORD=<file> make_session <folder with libsd.irx and sg2iopm1.irx> <scenario> <seed>
//
// Makes a recording without the game: loads the two original modules and sends commands that no player would hear in one
// session. The scenarios:
//   game     like the engine: samples are loaded, notes play with effects, stereo streams run, pause and end
//   random   every command in any order, with sensible and with strange numbers
//   input    the six commands of the sound input, which the engine never sends
//   limits   full queues, calls with 1024 commands, unknown functions, calls that have to wait, commands before init
// Numbers for which the driver stops with a message (README.md lists them) are left out: the original crashes on them or
// writes to memory that is not its own.
#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Words = std::vector<std::uint32_t>;

class Host final : public ps2x::iop::IopHost {
public:
    explicit Host(std::string folder) : memory(32u << 20), folder_(std::move(folder)) {}

    std::vector<std::uint8_t> memory; // of the main processor

    bool readGuest(std::uint32_t address, void* to, std::size_t size) const override {
        std::memcpy(to, &memory.at(address), size);
        return true;
    }
    bool writeGuest(std::uint32_t address, const void* from, std::size_t size) override {
        std::memcpy(&memory.at(address), from, size);
        return true;
    }
    bool zeroGuest(std::uint32_t address, std::size_t size) override {
        std::memset(&memory.at(address), 0, size);
        return true;
    }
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
    bool readHostFile(std::uint64_t handle, std::uint64_t offset, void* to, std::size_t size, std::size_t& read) override {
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
        if (level >= ps2x::iop::LogLevel::Warning) std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    }

private:
    std::string folder_;
    std::map<std::uint64_t, std::vector<std::uint8_t>> files_;
    std::uint64_t handles_ = 0;
};

class Session {
public:
    Session(const std::string& folder, unsigned seed) : host_(folder), iop_(host_), random_(seed) {
        for (const char* name : {"libsd.irx", "sg2iopm1.irx"})
            if ((seed % 2 ? iop_.loadModule(name) : load_as_the_game_does(folder + '/' + name)).moduleId <= 0)
                throw std::runtime_error(std::string("cannot load ") + name);
        wait(100000);
        samples_ = iop_.allocateMemory(sample_bytes);
        stream_ = iop_.allocateMemory(stream_bytes);
        if (!samples_ || !stream_) throw std::runtime_error("no memory in the IOP");
        write(samples_, adpcm(sample_bytes));
        write(stream_, adpcm(stream_bytes));
    }

    static constexpr std::uint32_t sample_bytes = 0x20000, stream_bytes = 0x20000, tick = 4915200; // EE cycles of 1/60 s

    std::uint32_t any() { return static_cast<std::uint32_t>(random_()); }
    std::uint32_t below(std::uint32_t end) { return any() % end; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }
    // Now sensible, now a number in which every bit is random.
    std::uint32_t mostly(std::uint32_t end) { return chance(80) ? below(end) : any(); }

    void add(std::uint32_t number, std::uint32_t a = 0, std::uint32_t b = 0, std::uint32_t c = 0) {
        commands_.insert(commands_.end(), {number, a, b, c});
    }
    void call(std::uint32_t function = 0) {
        ps2x::iop::RpcRequest request;
        request.sid = 0x11223344;
        request.function = function;
        request.send = {0x100000, static_cast<std::uint32_t>(commands_.size() * 4)};
        request.receive = {0x200000, 0x1C0};
        if (!commands_.empty()) std::memcpy(&host_.memory[0x100000], commands_.data(), commands_.size() * 4);
        commands_.clear();
        if (!iop_.handleRpc(request).handled) throw std::runtime_error("the call was not taken");
    }
    void wait(std::uint32_t cycles) {
        waited_ += cycles;
        while (cycles) {
            const std::uint32_t step = std::min(cycles, 1000 + below(3000));
            iop_.runEeCycles(step);
            cycles -= step;
        }
    }
    void frame() { call(); wait(tick); }
    // Commands that stop and start the sound input. ps2xIOP ends a transfer also after it was stopped, and the late
    // interrupt then hits what was started since. To keep that out, there is some time after each stop.
    void stop_input(std::uint32_t number) {
        add(number);
        stopped_ = waited_;
        started_ = false;
    }
    [[nodiscard]] bool may_start_input() const { return waited_ - stopped_ > 20000; }

    void game();
    void random_commands();
    void input();
    void limits();

private:
    // The game copies a module into memory and has it loaded from there.
    ps2x::iop::ModuleLoadResult load_as_the_game_does(const std::string& file) {
        std::ifstream input(file, std::ios::binary);
        const std::vector<std::uint8_t> image{std::istreambuf_iterator<char>(input), {}};
        const std::uint32_t place = iop_.allocateMemoryHigh(static_cast<std::uint32_t>(image.size()));
        write(place, image);
        const auto result = iop_.loadModuleIopBuffer(place);
        (void)iop_.freeMemory(place);
        return result;
    }
    // Sound data with sensible headers; every few blocks one that ends or repeats.
    std::vector<std::uint8_t> adpcm(std::uint32_t size) {
        std::vector<std::uint8_t> data(size);
        for (std::uint32_t i = 0; i < size; ++i) {
            if (i % 16 == 0) data[i] = static_cast<std::uint8_t>(below(5) << 4 | (4 + below(9)));
            else if (i % 16 == 1) data[i] = static_cast<std::uint8_t>(below(40) == 0 ? below(8) : 0);
            else data[i] = static_cast<std::uint8_t>(any());
        }
        return data;
    }
    void write(std::uint32_t address, const std::vector<std::uint8_t>& data) {
        if (!iop_.writeMemory(address, data.data(), data.size())) throw std::runtime_error("cannot write to the IOP");
    }
    void upload(std::uint32_t chip_address, std::uint32_t size) {
        add(19, samples_ + below(16) * 0x800, chip_address, size);
        do frame(); while (host_.memory[0x200184] != 0);
    }
    void pitch(std::uint32_t voice, bool in_table);

    Host host_;
    ps2x::iop::IopSubsystem iop_;
    std::mt19937 random_;
    Words commands_;
    std::uint32_t samples_ = 0, stream_ = 0;
    std::uint64_t waited_ = 100000, stopped_ = 0;
    bool started_ = false; // the sound input
};

void Session::pitch(std::uint32_t voice, bool sensible) {
    const std::uint32_t center = sensible ? 48 + below(24) : below(128), note = sensible ? 36 + below(48) : below(128);
    // Bend and range that stay in the table.
    const std::uint32_t range = below(sensible ? 13 : 10), bend = below(128), fine = below(sensible ? 16 : 64) & 0xFF;
    add(4, voice, center << 24 | note << 16 | fine << 8 | bend, range << 24 | (sensible ? 0x1000 : below(0x10000)));
}

void Session::game() {
    add(17);
    add(22);
    for (std::uint32_t core = 0; core < 2; ++core) add(6, core, 0x3FFF, 0x3FFF);
    frame();
    for (std::uint32_t i = 0; i < 8; ++i) upload(0x5010 + i * 0x8000, 0x8000);
    for (std::uint32_t core = 0; core < 2; ++core) {
        add(11, core, core ? 0x1FFFFF : 0x1DFFFF);
        add(16, core, 64);
        add(15, core, 64);
        add(14, core, 0x2000, 0x2000);
        add(core ? 12 : 13, core, 3 + core);
    }
    frame();
    std::uint32_t effect0 = 0, effect1 = 0, open = 0;
    const std::uint32_t voices[2] = {40, 41};
    for (int i = 0; i < 900; ++i) {
        std::uint32_t on0 = 0, on1 = 0, off0 = 0, off1 = 0;
        for (std::uint32_t k = below(4); k; --k) {
            const std::uint32_t voice = below(40);
            const std::uint32_t bit = 1u << voice % 24;
            if (chance(65)) {
                add(1, voice, below(0x3FFF), chance(20) ? 0u - below(0x3FFF) : below(0x3FFF));
                add(2, voice, 0x8000 | below(0x7FFF), below(0x2000) | 0x4000);
                add(3, voice, 0x5010 + below(0x3F00) * 16);
                pitch(voice, true);
                (voice < 24 ? on0 : on1) |= bit;
            } else {
                (voice < 24 ? off0 : off1) |= bit;
            }
        }
        if (chance(5)) add(9, 0, effect0 = any() & 0xFFFFFF, effect1 = any() & 0xFFFFFF);
        if (chance(2)) add(10, 0, any() & any() & 0xFFFFFF, any() & any() & 0xFFFFFF);
        if (on0 | on1) add(7, 0, on0, on1);
        if (off0 | off1) add(8, 0, off0, off1);
        if (chance(1)) add(chance(50) ? 13 : 12, below(2), below(10));

        const std::uint32_t both = 3u << (voices[0] - 24);
        if (open == 0 && chance(10)) {
            const std::uint32_t loop = 0x1000u << below(3), total = loop * 4;
            for (std::uint32_t side = 0; side < 2; ++side) {
                const std::uint32_t chip = 0x60000 + side * 0x8000;
                add(24, voices[side] << 24 | 2 << 16 | loop | chip >> 16, chip << 16 | total >> 8,
                    total << 24 | (stream_ + side * 0x400));
            }
            add(26, 0, both, 0x3000 << 16 | 0x2800);
            add(27, 0, both, 44100);
            add(28, 0, both);
            open = 1;
        } else if (open == 1) {
            if (chance(4)) add(27, 0, both, chance(30) ? 0 : 22050 + below(30000));
            if (chance(4)) add(26, 0, both, below(0x3FFF) << 16 | below(0x3FFF));
            if (chance(1)) { add(29, 0, both); open = 2; }
            if (chance(5)) write(stream_ + below(32) * 0x800, adpcm(0x800));
        } else if (open == 2 && chance(20)) {
            for (const std::uint32_t voice : voices) add(25, voice);
            open = 0;
        }
        frame();
    }
    (void)effect0; (void)effect1;
}

void Session::random_commands() {
    add(17, below(2));
    add(22);
    add(30);
    frame();
    if (chance(70)) upload(0x5000, 0x8000);
    std::uint32_t loops[48] = {};
    for (int i = 0; i < 700; ++i) {
        for (std::uint32_t k = below(12); k; --k) {
            const std::uint32_t voice = chance(90) ? below(48) : below(200), core = below(2), mask = 0xFFFFFF;
            switch (const std::uint32_t number = below(36)) {
            case 1: add(1, voice, mostly(0x4000), mostly(0x4000)); break;
            case 2: add(2, voice, any(), any()); break;
            case 3: add(3, voice, mostly(0x40000), any()); break;
            case 4: pitch(voice, chance(50)); break;
            case 5: add(5, below(3), chance(80) ? voice : any() & 0xFFF, any()); break;
            case 6: case 21: add(number, chance(80) ? core : below(16), mostly(0x4000), mostly(0x4000)); break;
            case 7: case 8: case 9: case 10: add(number, any(), chance(80) ? any() & mask : any(), any() & any()); break;
            case 11: add(11, core, any()); break;
            case 12: add(12, core, chance(80) ? below(10) : chance(50) ? below(12) | 0x100 : any() & ~0x300u); break;
            case 13: add(13, core, chance(90) ? below(10) : any()); break;
            case 14: case 15: case 16: add(number, core, any() & 0x7FFF, any()); break;
            // Not 0: after a transfer the library waits for a status bit that ps2xIOP never clears, and its call fails.
            case 17: if (chance(5)) add(17, 1 + below(3)); break;
            case 18: case 22: case 23: if (chance(20)) add(number, any(), any(), any()); break;
            case 19: case 20: add(number, samples_ + below(0x8000), mostly(0x200000), chance(90) ? below(0x3000) : 0); break;
            case 24: {
                const std::uint32_t v = below(48), channels = below(6), chip = 0x80000 + v * 0x8000;
                loops[v] = below(0x81) << 8;
                const std::uint32_t total = chance(90) ? 0x4000 + below(0x4000) : 0;
                add(24, v << 24 | channels << 16 | loops[v] | (chip >> 16 & 0xFF), chip << 16 | total >> 8, total << 24 | stream_);
                break;
            }
            case 25: add(25, below(48), any(), any()); break;
            case 26: case 27: add(number, any() & any(), any() & any(), number == 27 ? mostly(96000) : any()); break;
            case 28: add(28, any() & any() & any() & any(), any() & any() & any() & any()); break;
            case 29: add(29, any() & any(), any() & any()); break;
            case 30: if (may_start_input() && !started_) add(30); break;
            case 31: case 33: if (chance(30)) stop_input(number); break;
            case 32: if (may_start_input() && (started_ = true)) add(32, samples_ + below(0x4000), below(0x8000) & ~3u); break;
            case 34: add(34, any(), any()); break;
            case 35: add(35, below(3)); break;
            default: add(0, any(), any(), any()); break;
            }
        }
        call(chance(2) ? any() | 1 : 0);
        wait(chance(60) ? below(200000) : below(tick));
        if (chance(3)) write(samples_ + below(0x100) * 0x80, adpcm(0x1000));
    }
}

void Session::input() {
    add(17);
    add(22);
    add(34, 0x3FFF, 0x2000);
    add(30);
    frame();
    for (int i = 0; i < 300; ++i) {
        const std::uint32_t kind = below(60);
        if (i == 3 || kind == 0) {
            stop_input(31 + (kind & 2));
            frame();
            add(32, samples_ + below(16) * 0x400, 0x800 + below(32) * 0x400);
        }
        if (kind == 1) add(34, mostly(0x8000), mostly(0x8000));
        if (kind == 2) add(35, below(2));
        if (kind == 3) stop_input(33);
        if (kind == 4) add(7, 0, any() & 0xFFFFFF, any() & 0xFFFFFF);
        if (kind == 5) add(19, samples_, 0x5000, 0x1000);
        call();
        wait(tick / (1 + below(4)));
    }
    add(31);
    frame();
}

void Session::limits() {
    for (std::uint32_t i = 0; i < 20; ++i) add(1, i, 0x1000, 0x1000); // before init
    frame();
    frame();
    add(17);
    add(22);
    for (std::uint32_t core = 0; core < 2; ++core) add(6, core, 0x3FFF, 0x3FFF);
    frame();
    upload(0x5000, 0x8000);
    for (const std::uint32_t jobs : {63u, 64u, 65u, 100u, 200u}) {
        for (std::uint32_t i = 0; i < jobs; ++i) add(19, samples_ + i * 64, 0x5000 + i * 256, 64 + i);
        for (int i = 0; i < 6; ++i) frame();
    }
    for (const std::uint32_t count : {1022u, 1023u, 1024u}) {
        for (std::uint32_t i = 0; i < count; ++i) add(1, i % 48, i, count);
        frame();
    }
    for (const std::uint32_t function : {1u, 2u, 0x80000000u}) {
        add(1, 0, function, function);
        call(function);
        wait(tick);
    }
    // Calls that wait: the effect's memory is cleared while the engine's thread is held up, with and without transfers.
    for (std::uint32_t mode = 0; mode < 12; ++mode) {
        for (std::uint32_t core = 0; core < 2; ++core) {
            add(11, core, core ? 0x1FFFFF : 0x1DFFFF);
            if (chance(50)) add(19, samples_, 0x5000, 0x4000);
            add(12, core, mode | 0x100);
            add(7, 0, any() & 0xFFFFFF, any() & 0xFFFFFF);
        }
        call();
        wait(below(tick));
        add(13, mode & 1, 9 - mode % 10);
        add(12, mode & 1, mode % 10 | 0x100);
        call();
        wait(below(300000));
    }
    // More stream jobs than the queue holds.
    for (std::uint32_t v = 0; v < 48; ++v) add(24, v << 24 | 1 << 16 | 0x400 | 0x08, v * 0x400u << 16 | 0x40, stream_);
    frame();
    for (int i = 0; i < 4; ++i) add(28, 0xFFFFFF, 0xFFFFFF);
    for (int i = 0; i < 200; ++i) { call(); wait(tick / 4); }
    for (std::uint32_t v = 0; v < 48; v += 5) add(25, v);
    for (int i = 0; i < 60; ++i) { call(); wait(tick / 4); }
    add(29, 0xFFFFFF, 0xFFFFFF);
    for (int i = 0; i < 60; ++i) { call(); wait(tick / 4); }
    add(18);
    frame();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: make_session <folder with the modules> game|random|input|limits <seed>\n");
        return 2;
    }
    try {
        Session session(argv[1], static_cast<unsigned>(std::atoi(argv[3])));
        const std::string scenario = argv[2];
        if (scenario == "game") session.game();
        else if (scenario == "random") session.random_commands();
        else if (scenario == "input") session.input();
        else if (scenario == "limits") session.limits();
        else throw std::runtime_error("no such scenario: " + scenario);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "make_session: %s\n", e.what());
        return 1;
    }
}
