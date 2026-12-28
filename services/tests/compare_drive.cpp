// usage: compare_drive <folder with CDVDMAN and CDVDFSV> <folder with file3.irx or file.irx> [seeds] [calls for each seed]
//
// The one drive below the disc service and FILE3. All three original modules in ps2xIOP, and services::Disc and
// services::File3 above one services::Drive: what does a call to the disc service do while FILE3 reads, and what does
// FILE3 do while another command is under way?
//
// The drive's hardware is not there. This file sets what CDVDMAN sees of it (the drive's status and CDVDMAN's own
// notes about a command that is under way); all that is refused is refused by CDVDMAN's own code. Reads of a free drive
// are done here. Not compared because of that: times, and how far FILE3's read is.
#include "board.h"
#include "cdvd_places.h"
#include "disc.h"
#include "drive.h"
#include "file3.h"
#include "file3_archive.h"

#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"
#include "src/emulator/core/iop_cpu.h"
#include "src/emulator/core/iop_memory.h"
#include "src/emulator/imports/iop_cdvd.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// ---- The drive below the original modules, in the place of ps2xIOP's own cdvdman

namespace {

struct DriveBelow {
    virtual ~DriveBelow() = default;
    // As while a sceCdRead is under way, or as after its end without an error. `looks`: how often sceCdSync(1) still
    // finds the drive busy.
    virtual void set_busy(bool busy, std::uint32_t looks) = 0;
    std::uint32_t refused = 0, reads = 0, reads_without_callback = 0; // of FILE3
};
DriveBelow* drive_below = nullptr; // ps2xIOP makes it by itself

} // namespace

namespace ps2x::iop::detail {

class IopCdvd::Impl final : public DriveBelow {
public:
    explicit Impl(IopMemory& memory) : memory_(memory) { drive_below = this; }
    ~Impl() override { drive_below = nullptr; }

    bool dispatch(std::uint16_t ordinal, IopCpuState& cpu) {
        const std::uint32_t a0 = cpu.gpr[4], a1 = cpu.gpr[5], a2 = cpu.gpr[6];
        if (ordinal == state_control && static_cast<std::int32_t>(a0) == -14) file_server_ = a1 - cdvd_places->address_of_state;
        if (!prepared()) return false;
        switch (ordinal) {
        case synchronise:
            // Whoever waits for the drive would sleep now until the read under way is over.
            if (busy_ && (a0 != 1 || looks_-- == 0)) set_busy(false, 0);
            return false;
        case read:
            if (busy_) {
                ++refused;
                return false;
            }
            for (std::uint32_t i = 0; i < a1; ++i) {
                std::uint8_t data[2048];
                services::tests::MadeArchive::read(a0 + i, 1, data);
                (void)memory_.writeRam(a2 + i * 2048, data, sizeof data);
            }
            ++reads;
            if (const std::uint32_t called = memory_.read32(manager_ + cdvd_places->callback)) callback_ = {called, 0, 1};
            else ++reads_without_callback;
            cpu.gpr[2] = 1;
            return true;
        default: return false; // the original's own
        }
    }
    std::optional<CompletionCallback> take() { return std::exchange(callback_, {}); }

    void set_busy(bool busy, std::uint32_t looks) override {
        if (!prepared()) throw std::logic_error("CDVDFSV has not begun");
        busy_ = busy;
        looks_ = looks;
        memory_.write8(0x1F402005, busy ? 0 : 0x40);
        const std::uint32_t state = manager_ + cdvd_places->state;
        memory_.write32(state + 4, !busy);
        memory_.write32(state + 16, busy);
        memory_.write8(state + 1, 0);
    }

private:
    enum Function : std::uint16_t { read = 6, synchronise = 11, state_control = 50 };

    bool prepared() {
        if (manager_ != 0) return true;
        if (file_server_ == 0) return false;
        const CdvdPlaces& places = *cdvd_places;
        const std::uint32_t found = memory_.read32(file_server_ + places.address_of_state);
        if (found == 0) return false;
        manager_ = found - places.state;
        memory_.write8(0x1F40200F, 0x14); // a DVD for the PlayStation 2
        memory_.write32(manager_ + places.media, 255);
        // "Are there two layers?": answered with success, and no.
        memory_.write32(manager_ + places.two_layers, 0x03E00008);
        memory_.write32(manager_ + places.two_layers + 4, 0x24020001);
        memory_.write8(manager_ + places.layers_known, 0);
        set_busy(false, 0);
        return true;
    }

    IopMemory& memory_;
    std::uint32_t file_server_ = 0, manager_ = 0, looks_ = 0;
    bool busy_ = false;
    std::optional<CompletionCallback> callback_;
};

IopCdvd::IopCdvd(IopHost&, IopMemory& memory, IopKernel&) : m_impl(std::make_unique<Impl>(memory)) {}
IopCdvd::~IopCdvd() = default;
void IopCdvd::reset() noexcept {}
bool IopCdvd::dispatchImport(std::uint16_t ordinal, IopCpuState& cpu) { return m_impl->dispatch(ordinal, cpu); }
std::optional<IopCdvd::CompletionCallback> IopCdvd::takeCompletionCallback() noexcept { return m_impl->take(); }

} // namespace ps2x::iop::detail

namespace {

using namespace services;
using tests::ArchiveFile;
using tests::MadeArchive;

constexpr std::uint32_t ring_bytes = 0x2000, buffer_sectors = 128, answer_number = 1, request_number = 1;
constexpr std::uint32_t sent_at = 0x100000, answered_at = 0x200000, edges_at = 0x2F0000, progress_at = 0x2F0100,
                        found_at = 0x2F0200, data_at = 0x300000, file_at = 0x800000;

const MadeArchive& archive() {
    static const MadeArchive made({{"big.bin", 0, 200000}, {"small.bin", 0, 5000}});
    return made;
}
Bytes load_request(std::uint32_t id, const char* path) {
    const auto& files = archive().files();
    const auto file = std::ranges::find(files, std::string(path), &ArchiveFile::path);
    return tests::request(11, 0x1000, id, {file_at, 0, file->size, 4}, std::string("/") + path);
}

struct Copy {
    std::uint32_t address;
    Bytes data;
    bool operator==(const Copy&) const = default;
};
struct Outcome {
    Bytes answer;
    std::vector<Copy> copies; // without how far a read is: that depends on the time
    std::uint32_t told = 0;   // how often it was told
};
void sort_out(Outcome& outcome, std::vector<Copy> copies) {
    for (Copy& copy : copies) {
        if (copy.address >= file_at) continue; // FILE3's
        if (copy.address == progress_at) ++outcome.told;
        else outcome.copies.push_back(std::move(copy));
    }
}

class Host : public ps2x::iop::IopHost {
public:
    Host(std::string system, std::string game) : memory(16u << 20), folders_{std::move(system), std::move(game)} {}

    Bytes memory; // of the main processor
    std::vector<Copy> copies;
    std::uint32_t ring = 0, finished = 0; // FILE3's answers that say "done"

    bool readGuest(std::uint32_t address, void* to, std::size_t size) const override {
        std::memcpy(to, &memory.at(address), size);
        return true;
    }
    bool writeGuest(std::uint32_t address, const void* from, std::size_t size) override {
        std::memcpy(&memory.at(address), from, size);
        const auto* bytes = static_cast<const std::uint8_t*>(from);
        if (address >= edges_at) copies.push_back({address, Bytes(bytes, bytes + size)});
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
        for (const std::string& folder : folders_) {
            std::ifstream file(folder + '/' + std::string(path), std::ios::binary);
            if (!file) continue;
            files_[++handles_] = {std::istreambuf_iterator<char>(file), {}};
            return handles_;
        }
        return 0;
    }
    bool hostFileSize(std::uint64_t handle, std::uint64_t& size) const override {
        size = files_.at(handle).size();
        return true;
    }
    bool readHostFile(std::uint64_t handle, std::uint64_t offset, void* to, std::size_t size,
                      std::size_t& read) override {
        const Bytes& file = files_.at(handle);
        read = offset < file.size() ? std::min<std::size_t>(size, file.size() - offset) : 0;
        if (read) std::memcpy(to, &file[offset], read);
        return true;
    }
    void closeHostFile(std::uint64_t handle) override { files_.erase(handle); }
    std::int32_t memoryCard(const ps2x::iop::MemoryCardRequest&) override { return 0; }
    bool hasGuestFunction(std::uint32_t) const override { return false; }
    bool invokeGuestFunction(std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t*) override { return false; }
    bool sendSifCommand(std::uint32_t number, const void* data, std::size_t size) override {
        const View packet = View(static_cast<const std::uint8_t*>(data), size).subspan(16);
        if (number != File3::set_register) finished += word(packet, 24);
        else if (word(packet, 0) == File3::buffer_sectors) ring = word(packet, 4);
        return true;
    }
    void log(ps2x::iop::LogLevel level, std::string_view text) override {
        if (level >= ps2x::iop::LogLevel::Warning)
            std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    }

private:
    std::vector<std::string> folders_;
    std::map<std::uint64_t, Bytes> files_;
    std::uint64_t handles_ = 0;
};

class Original {
public:
    Original(const std::string& system, const std::string& game, File3::Format format) : host_(system, game), iop_(host_) {
        for (const char* name : {"CDVDMAN", "CDVDFSV", format == File3::Format::file ? "file.irx" : "file3.irx"})
            if (iop_.loadModule(name).moduleId <= 0) throw std::runtime_error(std::string("cannot load ") + name);
        run(200);
        const Bytes& index = archive().index();
        const std::uint32_t place = iop_.allocateMemory(static_cast<std::uint32_t>(index.size()), 256);
        (void)iop_.writeMemory(place, index.data(), index.size());
        const std::uint32_t registers[]{MadeArchive::begin, place, answer_number, request_number, ring_bytes,
                                        buffer_sectors, 1};
        for (std::uint32_t i = 0; i < std::size(registers); ++i)
            command(File3::set_register, words({File3::archive_sector + i, registers[i]}), 0);
        for (int i = 0; i < 100 && host_.ring == 0; ++i) run(10);
        if (host_.ring == 0) throw std::runtime_error("the original FILE3 does not begin");
    }
    void run(std::uint64_t milliseconds) { iop_.runEeCycles(milliseconds * 294'912); }
    void load(const char* path) {
        const Bytes packet = load_request(++loads_, path);
        (void)iop_.writeMemory(host_.ring + place_, packet.data(), packet.size());
        place_ += static_cast<std::uint32_t>(packet.size());
        command(request_number, {}, static_cast<std::uint32_t>(packet.size()));
    }
    [[nodiscard]] std::uint32_t finished() const { return host_.finished; }
    Outcome call(std::uint32_t server, std::uint32_t function, const Bytes& sent, std::uint32_t answer_size) {
        host_.copies.clear();
        std::fill_n(host_.memory.begin() + answered_at, answer_size, std::uint8_t{0});
        std::ranges::copy(sent, host_.memory.begin() + sent_at);
        ps2x::iop::RpcRequest request;
        request.sid = server;
        request.function = function;
        request.send = {sent_at, static_cast<std::uint32_t>(sent.size())};
        request.receive = {answered_at, answer_size};
        if (!iop_.handleRpc(request).handled) throw std::runtime_error("the original did not take the call");
        const auto answer = host_.memory.begin() + answered_at;
        Outcome outcome{Bytes(answer, answer + answer_size), {}, 0};
        sort_out(outcome, std::exchange(host_.copies, {}));
        return outcome;
    }

private:
    void command(std::uint32_t number, View packet, std::uint32_t extra) {
        Bytes whole = words({static_cast<std::uint32_t>(16 + packet.size()) | extra << 8, 0, number, 0});
        whole.insert(whole.end(), packet.begin(), packet.end());
        if (!iop_.receiveSifCommand(whole.data(), whole.size()))
            throw std::runtime_error("the original took no command");
    }
    Host host_;
    ps2x::iop::IopSubsystem iop_;
    std::uint32_t place_ = 0, loads_ = 0;
};

class Ours final : public ae3::Outside {
public:
    explicit Ours(File3::Format format) : file3_(board_, drive_, {}, format) {
        const Bytes& index = archive().index();
        const auto size = static_cast<std::uint32_t>(index.size()), place = board_.heap().allocate(size);
        std::ranges::copy(index, board_.memory(place, size).begin());
        const std::uint32_t registers[]{MadeArchive::begin, place, answer_number, request_number, ring_bytes,
                                        buffer_sectors, 1};
        for (std::uint32_t i = 0; i < std::size(registers); ++i)
            (void)file3_.command(File3::set_register, words({File3::archive_sector + i, registers[i]}), 0, 0);
        finish();
    }
    void load(const char* path) {
        const Bytes packet = load_request(++loads_, path);
        const auto size = static_cast<std::uint32_t>(packet.size());
        if (place_ + size > ring_bytes) throw std::runtime_error("no room in the ring");
        std::ranges::copy(packet, board_.memory(ring_ + place_, size).begin());
        (void)file3_.command(request_number, {}, ring_ + place_, size);
        place_ += size;
    }
    void run_until_file3_reads() {
        while (!drive_.busy()) board_.run_to(board_.next_event());
        board_.run_to(board_.now() + millisecond);
        if (!drive_.busy()) throw std::runtime_error("our FILE3 does not read");
        take();
        copies_.clear();
    }
    void finish() {
        while (board_.next_event() != ~std::uint64_t{0}) board_.run_to(board_.next_event());
        take();
        copies_.clear();
    }
    Outcome call(std::uint32_t server, std::uint32_t function, const Bytes& sent, std::uint32_t answer_size) {
        board_.expect(++number_, answer_size);
        answered_ = false;
        disc_.call(server, function, sent, answer_size, number_);
        for (take(); !answered_; take()) board_.run_to(board_.next_event());
        Outcome outcome{answer_, {}, 0};
        sort_out(outcome, std::exchange(copies_, {}));
        return outcome;
    }
    [[nodiscard]] bool busy() const { return drive_.busy(); }

    std::uint32_t disc_sectors() override { return 1u << 20; }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        MadeArchive::read(sector, count, to);
        return true;
    }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2006, 1, 1, 0, 0, 0}; }
    std::string card_folder(unsigned) override { return {}; }

private:
    void take() {
        for (auto& event : board_.take_events()) {
            if (event.kind == ClockBoard::Event::Kind::copy) {
                copies_.push_back({event.address, std::move(event.data)});
            } else if (event.kind == ClockBoard::Event::Kind::answer) {
                answer_ = std::move(event.data);
                answered_ = true;
            } else if (event.number == File3::set_register && word(event.data, 0) == File3::buffer_sectors) {
                ring_ = word(event.data, 4);
            }
        }
    }
    ClockBoard board_{*this};
    Drive drive_{board_};
    Disc disc_{board_, drive_};
    File3 file3_;
    std::vector<Copy> copies_;
    Bytes answer_;
    bool answered_ = false;
    std::uint32_t number_ = 0, ring_ = 0, place_ = 0, loads_ = 0;
};

struct Totals {
    std::map<std::string, std::uint64_t> calls;
    std::uint64_t waited = 0, differences = 0;
    std::uint64_t refused = 0, late_reads = 0, never_woken = 0;
};

void compare_calls(Original& original, Ours& ours, unsigned seed, int calls, Totals& totals) {
    std::mt19937 random(seed);
    const auto below = [&random](std::uint32_t end) { return static_cast<std::uint32_t>(random() % end); };
    const auto read = [&below](std::uint32_t to) {
        const std::uint32_t first = 100 + below(800), count = 1 + below(100), mode = 0x100 | below(7);
        return words({first, count, to, mode, edges_at, progress_at});
    };
    for (int step = 0; step < calls; ++step) {
        const char* what = "";
        std::uint32_t server = Disc::drive_server, function = 0, size = 4;
        Bytes sent;
        switch (below(9)) {
        case 0: what = "read to a line"; function = 1; sent = read(data_at + below(1000) * 64); break;
        case 1: what = "read between lines"; function = 1; sent = read(data_at + 1 + below(63)); break;
        case 2: what = "read into second memory"; function = 13; sent = read(0x80000); size = 0; break;
        case 3: what = "seek"; function = 5; sent = words({below(1000)}); break;
        case 4: what = "standby, stop, pause"; function = 6 + below(3); break;
        case 5: what = "drive ready"; function = 14; break;
        case 6: what = "disc ready"; server = Disc::ready_server; sent = words({1 + below(7)}); break;
        case 7:
            what = "time limit";
            server = Disc::control_server;
            function = 0x25;
            sent = words({1 + below(2), 5000});
            break;
        default:
            what = "search";
            server = Disc::search_server;
            sent.assign(300, 0x55);
            std::fill(sent.begin() + 36, sent.end(), std::uint8_t{0});
            std::ranges::copy(std::string("\\DATA.BIN;1"), sent.begin() + 36);
            put(std::span(sent), 292, found_at);
        }
        ++totals.calls[what];
        ours.load("big.bin");
        ours.run_until_file3_reads();
        const Outcome mine = ours.call(server, function, sent, size);
        totals.waited += !ours.busy();
        const Bytes my_error = ours.call(Disc::control_server, 4, {}, 4).answer;
        ours.finish();

        drive_below->set_busy(true, mine.told);
        const Outcome theirs = original.call(server, function, sent, size);
        const Bytes their_error = original.call(Disc::control_server, 4, {}, 4).answer;
        drive_below->set_busy(false, 0);

        if (mine.answer == theirs.answer && mine.copies == theirs.copies && mine.told == theirs.told &&
            my_error == their_error)
            continue;
        ++totals.differences;
        std::printf("seed %u call %d %s, function %u: answer %x / %x, error %u / %u, %zu / %zu copies, told %u / %u\n",
                    seed, step, what, function, word(theirs.answer, 0), word(mine.answer, 0), word(their_error, 0),
                    word(my_error, 0), theirs.copies.size(), mine.copies.size(), theirs.told, mine.told);
    }
}

// FILE3 wants to read while the drive is busy for somebody else.
void compare_file3_waiting(Original& original, File3::Format format, unsigned seed, Totals& totals) {
    original.load("small.bin");
    original.run(500);
    if (original.finished() != 1 || drive_below->reads_without_callback != 0)
        throw std::runtime_error("the original FILE3 does not even load from a free drive");
    drive_below->set_busy(true, ~0u);
    const std::uint32_t before = drive_below->refused, reads = drive_below->reads, milliseconds = 100 + seed % 100;
    original.load("small.bin");
    original.run(milliseconds);
    const std::uint32_t refused = drive_below->refused - before;
    totals.refused += refused;
    // The first time at once.
    const std::uint32_t pause = format == File3::Format::file ? 16 : 10;
    if (refused < milliseconds / pause || refused > milliseconds / pause + 1 || drive_below->reads != reads) {
        ++totals.differences;
        std::printf("seed %u: FILE3 asked %u times in %u ms\n", seed, refused, milliseconds);
    }
    drive_below->set_busy(false, 0);
    original.run(2000);
    totals.late_reads += drive_below->reads - reads;
    totals.never_woken += original.finished() == 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: compare_drive <folder with CDVDMAN and CDVDFSV> <folder with file3.irx or file.irx> [seeds] "
                             "[calls for each seed]\n");
        return 2;
    }
    const unsigned seeds = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 50;
    const int calls = std::min(argc > 4 ? std::atoi(argv[4]) : 60, 100); // so many loads fit into the ring
    const auto format = std::ifstream(std::string(argv[2]) + "/file.irx") ? File3::Format::file : File3::Format::file3;
    find_cdvd_places(argv[1]);
    Totals totals;
    for (unsigned seed = 1; seed <= seeds && totals.differences < 20; ++seed) {
        try {
            Original original(argv[1], argv[2], format);
            Ours ours(format);
            compare_calls(original, ours, seed, calls, totals);
            compare_file3_waiting(original, format, seed, totals);
        } catch (const std::exception& e) {
            std::printf("seed %u stopped: %s\n", seed, e.what());
            ++totals.differences;
        }
    }
    const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
    std::uint64_t all = 0;
    for (const auto& [name, count] : totals.calls) {
        std::printf("%8llu %s\n", number(count), name.c_str());
        all += count;
    }
    std::printf("%llu calls while FILE3 reads, %llu of them waited for its end\n", number(all), number(totals.waited));
    std::printf("FILE3 while another command is under way: refused %llu times, %llu reads after it; %llu of %u times "
                "nobody told the original FILE3 that its read had ended\n",
                number(totals.refused), number(totals.late_reads), number(totals.never_woken), seeds);
    std::printf("%llu differences\n", number(totals.differences));
    return totals.differences ? 1 : 0;
}
