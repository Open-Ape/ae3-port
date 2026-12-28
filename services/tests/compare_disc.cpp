// usage: compare_disc <folder with CDVDMAN and CDVDFSV> [seeds] [calls for each seed]
//
// The same calls for the original modules in ps2xIOP and for services::Disc: answers, copies into the main memory with
// their order, and what arrives in the second processor's memory.
//
// CDVDFSV and CDVDMAN are both the originals. ps2xIOP has no drive, so this file puts one in: it takes the place of
// ps2xIOP's own cdvdman (class IopCdvd, linked before the library), starts the originals' functions for everything that
// needs no drive, and does the reads itself. Not compared because of that: times, what CDVDMAN does between its
// interrupts, the information about a disc's second layer, and which error a drive reports.
//
// Both modules read unaligned words with LWL and LWR right behind each other. ps2xIOP needs a correction for that (services/README.md),
// or it loses the first half of the word.
#include "board.h"
#include "cdvd_places.h"
#include "disc.h"

#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"
#include "src/emulator/core/iop_cpu.h"
#include "src/emulator/core/iop_memory.h"
#include "src/emulator/imports/iop_cdvd.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using services::Bytes;
using services::Disc;
using services::sector_size;

// A disc made up for the test: ISO 9660 with a few directories, everything else a pattern.
class Outside final : public ae3::Outside {
public:
    static constexpr std::uint32_t sectors = 2000, first_file = 300;

    explicit Outside(std::mt19937& random) {
        const auto below = [&random](std::uint32_t end) { return static_cast<std::uint32_t>(random() % end); };
        sector(16)[0] = 1;
        std::memcpy(&sector(16)[1], "CD001", 5);
        const std::vector<std::pair<std::string, int>> directories{
            {std::string(1, '\0'), 1}, {"DATA", 1}, {"IRX", 1}, {"SUB", 2}, {"DEEP", 4}};
        std::size_t at = 0;
        for (std::size_t i = 0; i < directories.size(); ++i) {
            const auto& [name, above] = directories[i];
            Bytes& table = sector(257);
            table[at] = static_cast<std::uint8_t>(name.size());
            word(table, at + 2, 261 + static_cast<std::uint32_t>(i));
            table[at + 6] = static_cast<std::uint8_t>(above);
            std::memcpy(&table[at + 8], name.data(), name.size());
            at += 8 + name.size() + name.size() % 2;
            fill(sector(261 + static_cast<std::uint32_t>(i)), i, below);
        }
    }

    std::uint32_t disc_sectors() override { return sectors; }
    bool read_disc(std::uint32_t first, std::uint32_t count, std::uint8_t* to) override {
        for (std::uint32_t i = 0; i < count; ++i) {
            if (first + i >= sectors || bad.contains(first + i)) return false;
            if (const auto known = known_.find(first + i); known != known_.end())
                std::ranges::copy(known->second, to + std::size_t{i} * sector_size);
            else
                for (std::uint32_t k = 0; k < sector_size; ++k)
                    to[std::size_t{i} * sector_size + k] =
                        static_cast<std::uint8_t>((first + i) * 37 + k * 11 + k / 256);
        }
        return true;
    }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override {
        const std::time_t japan = std::time(nullptr) + 9 * 60 * 60;
        const std::tm t = *std::gmtime(&japan);
        return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec};
    }
    std::string card_folder(unsigned) override { return {}; }

    std::set<std::uint32_t> bad;
    std::vector<std::string> names; // paths of the files

private:
    Bytes& sector(std::uint32_t number) {
        Bytes& data = known_[number];
        data.resize(sector_size);
        return data;
    }
    static void word(Bytes& data, std::size_t at, std::uint32_t value) { std::memcpy(&data[at], &value, 4); }

    template <typename Below>
    void fill(Bytes& data, std::size_t directory, const Below& below) {
        static const char* const folders[]{"\\", "\\DATA\\", "\\IRX\\", "\\DATA\\SUB\\", "\\DATA\\SUB\\DEEP\\"};
        const std::uint32_t files = below(4) == 0 ? 70 : 3 + below(12); // sometimes more than CDVDMAN remembers
        std::size_t at = 0;
        for (std::uint32_t i = 0; i < files; ++i) {
            std::string name = i < 2 ? std::string(1, static_cast<char>(i))
                                     : "F" + std::to_string(below(1000)) + (below(5) ? ".BIN;1" : ".LONGERNAME;1");
            if (i > 1 && below(6) == 0) name = "A_VERY_LONG_NAME_HERE" + std::to_string(i) + ".X;1";
            const std::size_t size = 33 + name.size() + (name.size() % 2 ? 0 : 1);
            if (at + size > sector_size) break;
            data[at] = static_cast<std::uint8_t>(size);
            word(data, at + 2, first_file + below(500));
            word(data, at + 10, below(1u << 20));
            for (std::size_t k = 18; k < 24; ++k) data[at + k] = static_cast<std::uint8_t>(1 + below(120));
            data[at + 25] = i < 2 ? 2 : 0;
            data[at + 32] = static_cast<std::uint8_t>(name.size());
            std::memcpy(&data[at + 33], name.data(), name.size());
            if (i > 1) names.push_back(folders[directory] + name);
            at += size;
        }
    }

    std::map<std::uint32_t, Bytes> known_;
};

Outside* disc_in_drive = nullptr; // for the replacement of IopCdvd, which ps2xIOP makes by itself

} // namespace

// ---- The drive below the original modules

namespace ps2x::iop::detail {

class IopCdvd::Impl {
public:
    explicit Impl(IopMemory& memory) : memory_(memory) {}

    bool dispatch(std::uint16_t ordinal, IopCpuState& cpu) {
        std::uint32_t& result = cpu.gpr[2];
        const std::uint32_t a0 = cpu.gpr[4], a1 = cpu.gpr[5], a2 = cpu.gpr[6], a3 = cpu.gpr[7];
        if (ordinal == state_control && static_cast<std::int32_t>(a0) == -14) {
            file_server_ = a1 - cdvd_places->address_of_state; // CDVDFSV asks once, at its start
            return false;
        }
        if (file_server_ != 0 && !prepared_ && memory_.read32(file_server_ + cdvd_places->address_of_state) != 0) prepare();
        switch (ordinal) {
        case read_dvd_sectors:
            start(a0, a1, a2, a3, memory_.read32(cpu.gpr[29] + 16));
            result = may_read();
            return true;
        case synchronise: result = wait(a0); return true;
        case read: result = read_all(a0, a1, a2); return true;
        case position: result = position_after(looks_ - 1); return true;
        case seek: case standby: case stop: case pause: set_error(0); result = 1; return true;
        default: return false; // the original's own
        }
    }

private:
    enum Function : std::uint16_t {
        standby = 5, seek = 7, synchronise = 11, stop = 15, pause = 38, position = 44, state_control = 50,
        read_dvd_sectors = 63, read = 114
    };
    void prepare() {
        prepared_ = true;
        const CdvdPlaces& places = *cdvd_places;
        manager_ = memory_.read32(file_server_ + places.address_of_state) - places.state;
        memory_.write8(0x1F40200F, 0x14); // a DVD for the PlayStation 2 ...
        memory_.write8(0x1F402005, 0x40); // ... in a drive that is ready
        // CDVDMAN takes the kind of disc it may read from the boot information, which ps2xIOP does not have.
        memory_.write32(manager_ + places.media, 255);
        // CDVDMAN's search calls its own read and wait. They lead here now, through CDVDFSV's list of imports.
        jump(places.search_reads, file_server_ + places.import_of_read);
        jump(places.search_waits, file_server_ + places.import_of_wait);
        // "Are there two layers?": answered with success, and no.
        memory_.write32(manager_ + places.two_layers, 0x03E00008);
        memory_.write32(manager_ + places.two_layers + 4, 0x24020001);
        memory_.write8(manager_ + places.layers_known, 0);
    }
    void jump(std::uint32_t from, std::uint32_t to) {
        memory_.write32(manager_ + from, 0x08000000 | (to >> 2 & 0x03FFFFFF));
        memory_.write32(manager_ + from + 4, 0);
    }
    void set_error(std::uint8_t error) { memory_.write8(manager_ + cdvd_places->state + 1, error); }
    [[nodiscard]] bool may_read() const {
        const std::uint32_t type = memory_.read32(manager_ + cdvd_places->media);
        return type == 2 || type == 255;
    }

    // Whole sectors with their numbers in front, as CDVDFSV wants them.
    void load(std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) {
            std::array<std::uint8_t, sector_size> data{};
            if (!disc_in_drive->read_disc(sector_, 1, data.data())) {
                set_error(0x30);
                const std::uint32_t shared = manager_ + cdvd_places->state;
                if (memory_.read16(shared + 192) != 0 && (retries_ == 0 || retries_ > 4))
                    memory_.write16(shared + 194, 1);
                left_ = 0;
                return;
            }
            const std::uint32_t to = buffer_ + i * 2064, number = sector_ + 0x30000;
            for (std::uint32_t k = 0; k < 4; ++k)
                memory_.write8(to + k, static_cast<std::uint8_t>(number >> (24 - 8 * k)));
            (void)memory_.writeRam(to + 12, data.data(), data.size());
            ++sector_;
            --left_;
        }
    }
    void start(std::uint32_t sector, std::uint32_t count, std::uint32_t buffer, std::uint32_t mode,
               std::uint32_t block) {
        if (!may_read()) return;
        set_error(0);
        sector_ = sector;
        left_ = count;
        buffer_ = buffer;
        retries_ = memory_.read8(mode);
        if (block == 0) load(count);
    }
    std::uint32_t wait(std::uint32_t mode) {
        if (mode == 32) load(std::min(left_, 16u));
        if (mode != 1 || looks_ == looks_needed_) return 0;
        ++looks_;
        return 1;
    }
    std::uint32_t read_all(std::uint32_t sector, std::uint32_t count, std::uint32_t to) {
        looks_ = looks_needed_ = 0;
        if (!may_read()) {
            set_error(254);
            return 0;
        }
        set_error(0);
        // Each block of 16 sectors is there between two looks of CDVDFSV.
        blocks_.clear();
        for (std::uint32_t done = 0; done < count;) {
            const std::uint32_t limit = done == 0 && count > 64 && sector % 16 ? 16 - sector % 16 : 16;
            const std::uint32_t size = std::min(limit, count - done);
            blocks_.push_back(done);
            Bytes data(std::size_t{size} * sector_size);
            if (!disc_in_drive->read_disc(sector + done, size, data.data())) {
                set_error(0x30);
                break;
            }
            (void)memory_.writeRam(to + done * sector_size, data.data(), data.size());
            done += size;
        }
        looks_needed_ = static_cast<std::uint32_t>(blocks_.size());
        return 1;
    }
    [[nodiscard]] std::uint32_t position_after(std::uint32_t looks) const {
        return looks == 0 ? 0 : blocks_[looks - 1] * sector_size;
    }

    IopMemory& memory_;
    std::uint32_t file_server_ = 0, manager_ = 0;
    bool prepared_ = false;
    std::uint32_t sector_ = 0, left_ = 0, buffer_ = 0;
    std::uint8_t retries_ = 0;
    std::uint32_t looks_ = 0, looks_needed_ = 0;
    std::vector<std::uint32_t> blocks_;
};

IopCdvd::IopCdvd(IopHost&, IopMemory& memory, IopKernel&) : m_impl(std::make_unique<Impl>(memory)) {}
IopCdvd::~IopCdvd() = default;
void IopCdvd::reset() noexcept {}
bool IopCdvd::dispatchImport(std::uint16_t ordinal, IopCpuState& cpu) { return m_impl->dispatch(ordinal, cpu); }
std::optional<IopCdvd::CompletionCallback> IopCdvd::takeCompletionCallback() noexcept { return {}; }

} // namespace ps2x::iop::detail

namespace {

struct Copy {
    std::uint32_t address;
    Bytes data;
    bool operator==(const Copy&) const = default;
};
struct Outcome {
    Bytes answer;
    std::vector<Copy> copies;
};

constexpr std::uint32_t sent_at = 0x100000, answered_at = 0x200000, edges_at = 0x2F0000, progress_at = 0x2F0100,
                        found_at = 0x2F0200, data_at = 0x300000;

class Host final : public ps2x::iop::IopHost {
public:
    explicit Host(std::string folder) : memory(32u << 20), folder_(std::move(folder)) {}

    Bytes memory; // of the main processor
    std::vector<Copy> copies;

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
    void log(ps2x::iop::LogLevel level, std::string_view text) override {
        if (level >= ps2x::iop::LogLevel::Warning)
            std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    }

private:
    std::string folder_;
    std::map<std::uint64_t, Bytes> files_;
    std::uint64_t handles_ = 0;
};

class Original {
public:
    explicit Original(const std::string& folder) : host_(folder), iop_(host_) {
        for (const char* name : {"CDVDMAN", "CDVDFSV"})
            if (iop_.loadModule(name).moduleId <= 0) throw std::runtime_error(std::string("cannot load ") + name);
        iop_.runEeCycles(40'000'000);
    }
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
        Outcome outcome{Bytes(answer, answer + answer_size), host_.copies};
        // Ours says the version of the newer edition on every disc. The game's library only looks whether it is below 2.
        if (server == Disc::start_server)
            for (const std::size_t at : {std::size_t{4}, std::size_t{8}})
                if (services::word(outcome.answer, at) == cdvd_places->version)
                    services::put(outcome.answer, at, cdvd_editions[0].version);
        return outcome;
    }
    std::uint32_t allocate(std::uint32_t size) { return iop_.allocateMemory(size); }
    void clear(std::uint32_t address, std::uint32_t size) { (void)iop_.zeroMemory(address, size); }
    Bytes memory(std::uint32_t address, std::uint32_t size) {
        Bytes data(size);
        if (!iop_.readMemory(address, data.data(), size)) throw std::runtime_error("cannot read the original's memory");
        return data;
    }

private:
    Host host_;
    ps2x::iop::IopSubsystem iop_;
};

class Ours {
public:
    explicit Ours(Outside& outside) : board_(outside, fast()), drive_(board_), disc_(board_, drive_) {}
    Outcome call(std::uint32_t server, std::uint32_t function, const Bytes& sent, std::uint32_t answer_size) {
        board_.expect(++number_, answer_size);
        disc_.call(server, function, sent, answer_size, number_);
        while (board_.next_event() != ~std::uint64_t{0}) board_.run_to(board_.next_event());
        Outcome outcome;
        int answers = 0;
        for (auto& event : board_.take_events()) {
            if (event.kind == services::ClockBoard::Event::Kind::copy) {
                if (answers) throw std::runtime_error("a copy after the answer");
                outcome.copies.push_back({event.address, std::move(event.data)});
            } else {
                outcome.answer = std::move(event.data);
                ++answers;
            }
        }
        if (answers != 1) throw std::runtime_error("not one answer");
        return outcome;
    }
    std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) { return board_.memory(address, size); }

private:
    static services::Timing fast() {
        services::Timing timing;
        timing.like_the_console = false;
        return timing;
    }
    services::ClockBoard board_;
    services::Drive drive_;
    Disc disc_;
    std::uint32_t number_ = 0;
};

struct Counts {
    std::map<std::string, std::uint64_t> calls;
    std::uint64_t copies = 0, bytes = 0, second_bytes = 0, bad_reads = 0, found = 0, differences = 0;
};

class Comparison {
public:
    Comparison(const std::string& folder, unsigned seed, Counts& counts)
        : random_(seed), seed_(seed), outside_(random_), original_((disc_in_drive = &outside_, folder)),
          ours_(outside_), counts_(counts) {
        second_ = original_.allocate(second_size);
        if (!second_) throw std::runtime_error("no memory in the IOP");
    }
    void run(int calls) {
        for (step_ = 0; step_ < calls; ++step_) one_call();
    }

private:
    static constexpr std::uint32_t second_size = 200 * sector_size;

    std::uint32_t any() { return static_cast<std::uint32_t>(random_()); }
    std::uint32_t below(std::uint32_t end) { return any() % end; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }

    static Bytes request(std::initializer_list<std::uint32_t> values) { return services::words(values); }

    void compare(const char* what, std::uint32_t server, std::uint32_t function, const Bytes& sent,
                 std::uint32_t size) {
        ++counts_.calls[what];
        const Outcome theirs = original_.call(server, function, sent, size);
        const Outcome mine = ours_.call(server, function, sent, size);
        counts_.copies += theirs.copies.size();
        for (const Copy& copy : theirs.copies) counts_.bytes += copy.data.size();
        if (server == Disc::search_server && theirs.answer[0]) ++counts_.found;
        if (theirs.answer != mine.answer) differ(what, "answer", theirs.answer, mine.answer);
        if (theirs.copies == mine.copies) return;
        std::size_t at = 0;
        while (at < theirs.copies.size() && at < mine.copies.size() && theirs.copies[at] == mine.copies[at]) ++at;
        ++counts_.differences;
        std::printf("seed %u call %d %s: copy %zu of %zu / %zu", seed_, step_, what, at, theirs.copies.size(),
                    mine.copies.size());
        for (const auto* side : {&theirs, &mine})
            if (at < side->copies.size())
                std::printf(" | %x size %zx", side->copies[at].address, side->copies[at].data.size());
        if (at < theirs.copies.size() && at < mine.copies.size()) {
            const Bytes &left = theirs.copies[at].data, &right = mine.copies[at].data;
            for (std::size_t i = 0; i < std::min(left.size(), right.size()); ++i)
                if (left[i] != right[i]) {
                    std::printf(" | byte %zx: %02x / %02x", i, left[i], right[i]);
                    break;
                }
        }
        std::printf("\n");
    }
    void differ(const char* what, const char* part, services::View theirs, services::View mine) {
        ++counts_.differences;
        std::size_t at = 0;
        while (at < theirs.size() && at < mine.size() && theirs[at] == mine[at]) ++at;
        std::printf("seed %u call %d %s: %s differs at %zu: %02x / %02x\n", seed_, step_, what, part, at,
                    at < theirs.size() ? theirs[at] : 0, at < mine.size() ? mine[at] : 0);
    }

    std::uint32_t mode() {
        const std::uint32_t retries = chance(70) ? 0 : below(7);
        return retries | below(6) << 8 | (any() & 0xFF000000);
    }
    void bad_sectors(std::uint32_t first, std::uint32_t count) {
        outside_.bad.clear();
        if (!chance(12)) return;
        outside_.bad.insert(first + below(count + 2));
        ++counts_.bad_reads;
    }

    void main_read() {
        const std::uint32_t first = chance(3) ? below(100) : 300 + below(1000);
        const std::uint32_t count = chance(3) ? 0 : chance(70) ? 1 + below(6) : 1 + below(220);
        const std::uint32_t to = data_at + below(0x10000) * 64 + (chance(40) || count == 0 ? 0 : below(64));
        bad_sectors(first, count);
        compare("read into main memory", Disc::drive_server, 1,
                request({first, count, to, mode(), edges_at, progress_at}), chance(90) ? 0 : 16);
    }
    void second_read() {
        const std::uint32_t first = 300 + below(1000), count = chance(70) ? 1 + below(6) : 1 + below(190);
        const std::uint32_t to = second_ + below(64);
        original_.clear(second_, second_size);
        std::ranges::fill(ours_.memory(second_, second_size), std::uint8_t{0});
        bad_sectors(first, count);
        compare("read into second memory", Disc::drive_server, 13,
                request({first, count, to, mode(), edges_at, progress_at}), 0);
        const Bytes theirs = original_.memory(second_, second_size);
        const auto mine = ours_.memory(second_, second_size);
        counts_.second_bytes += count * sector_size;
        if (!std::ranges::equal(theirs, mine)) differ("read into second memory", "memory", theirs, mine);
    }
    std::string path() {
        std::string name = outside_.names[below(static_cast<std::uint32_t>(outside_.names.size()))];
        static const char* const strange[]{"", "\\", "\\\\", "\\DATA\\", "\\DATA", "DATA\\X", "\\NO\\F1.BIN;1",
                                           "\\DATA\\SUB", "\\.", "\\..", "\\DATA\\..", "\\DATA\\SUB\\DEEP\\",
                                           "\\\\\\\\\\\\\\\\\\\\A", "\\A"};
        switch (below(10)) {
        case 0: return strange[below(std::size(strange))];
        case 1: name[below(static_cast<std::uint32_t>(name.size()))] = static_cast<char>('A' + below(26)); return name;
        case 2: return name.substr(0, below(static_cast<std::uint32_t>(name.size()) + 1));
        case 3: return "\\" + name;
        case 4: return "\\DATA" + name.substr(0, 26);
        default: return name;
        }
    }
    void search() {
        outside_.bad.clear();
        if (chance(8)) outside_.bad = {std::array<std::uint32_t, 5>{16, 257, 261, 262, 264}[below(5)]};
        const std::uint32_t kind = below(10);
        const std::size_t entry = kind == 0 ? 32 : 36, size = kind == 0 ? 292 : kind == 1 ? 296 : 300;
        Bytes sent(size);
        for (std::size_t i = 0; i < entry; ++i) sent[i] = static_cast<std::uint8_t>(any());
        std::string name = path();
        // CDVDMAN has room for 31 letters between two strokes and writes over its stack with more.
        for (std::size_t at = 0, letters = 0; at < name.size(); ++at)
            if ((letters = name[at] == '\\' ? 0 : letters + 1) > 31) name.resize(at);
        std::memcpy(&sent[entry], name.data(), name.size());
        services::put(std::span(sent), entry + 256, found_at);
        compare("search", Disc::search_server, chance(90) ? 0 : any(), sent, 4);
    }
    void clock() {
        // The second may end between the two.
        const std::time_t before = std::time(nullptr);
        while (std::time(nullptr) == before && std::clock() % (CLOCKS_PER_SEC / 10) > CLOCKS_PER_SEC / 20) {}
        ++counts_.calls["clock"];
        for (int attempt = 0; attempt < 3; ++attempt) {
            const Bytes theirs = original_.call(Disc::control_server, 1, {}, 16).answer;
            const Bytes mine = ours_.call(Disc::control_server, 1, {}, 16).answer;
            if (theirs == mine) return;
            if (attempt == 2) differ("clock", "answer", theirs, mine);
        }
    }

    void one_call() {
        const std::uint32_t kind = below(100);
        if (kind < 35) main_read();
        else if (kind < 50) second_read();
        else if (kind < 70) search();
        else if (kind < 73) clock();
        else if (kind < 76) {
            outside_.bad.clear();
            static constexpr std::uint32_t types[]{2, 2, 2, 255, 255, 1, 0};
            Bytes sent = request({types[below(7)]});
            if (chance(20)) sent = request({services::word(sent, 0), below(2), any()});
            compare("media", Disc::control_server, 0x22, sent, 4);
        } else if (kind < 79) compare("drive ready", Disc::drive_server, 14, {}, 4);
        else if (kind < 82) compare("seek", Disc::drive_server, 5, request({below(1000)}), 4);
        else if (kind < 85) compare("standby, stop, pause", Disc::drive_server, 6 + below(3), {}, 4);
        else if (kind < 87)
            compare("disc ready", chance(50) ? Disc::ready_server : Disc::ready_server_old, below(3),
                    request({below(8)}), 4);
        else if (kind < 89) compare("start", Disc::start_server, below(3), request({below(5)}), 16);
        else if (kind < 91) compare("disc type", Disc::control_server, 3, {}, 4);
        else if (kind < 93)
            compare("priority", Disc::control_server, 0x23, request({chance(80) ? below(130) : any()}), 4);
        else if (kind < 95)
            compare("time limit", Disc::control_server, 0x25, request({below(4), 1000 + below(9000)}), 4);
        else compare("error", Disc::control_server, 4, {}, 4);
        compare("error", Disc::control_server, 4, {}, 4);
    }

    std::mt19937 random_;
    unsigned seed_;
    Outside outside_;
    Original original_;
    Ours ours_;
    Counts& counts_;
    std::uint32_t second_ = 0;
    int step_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: compare_disc <folder with CDVDMAN and CDVDFSV> [seeds] [calls for each seed]\n");
        return 2;
    }
    const unsigned seeds = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 200;
    const int calls = argc > 3 ? std::atoi(argv[3]) : 100;
    Counts counts;
    find_cdvd_places(argv[1]);
    for (unsigned seed = 1; seed <= seeds; ++seed) {
        try {
            Comparison(argv[1], seed, counts).run(calls);
        } catch (const std::exception& e) {
            std::printf("seed %u stopped: %s\n", seed, e.what());
            ++counts.differences;
        }
        if (counts.differences > 40) break;
    }
    std::uint64_t all = 0;
    for (const auto& [name, count] : counts.calls) {
        std::printf("%8llu %s\n", static_cast<unsigned long long>(count), name.c_str());
        all += count;
    }
    const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
    std::printf("%llu calls, %llu copies with %llu bytes, %llu bytes into second memory, "
                "%llu reads with a bad sector near, %llu files found: %llu differences\n",
                number(all), number(counts.copies), number(counts.bytes), number(counts.second_bytes),
                number(counts.bad_reads), number(counts.found), number(counts.differences));
    return counts.differences ? 1 : 0;
}
