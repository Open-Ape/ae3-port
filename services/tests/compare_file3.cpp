// usage: compare_file3 <folder with file3.irx or file.irx> [number of sessions] [first seed]
//
// file.irx is the earlier module of the Japanese disc: if the folder has it, it is the one that is compared.
//
// The original module in ps2xIOP and services::File3 get the same requests and the same disc; everything that leaves
// them must be the same: reads of the disc, copies into the main memory, commands, and their order. Requests come while
// nothing happens and also in the middle of a read of the disc: at the same read for both, so that different speeds
// make no difference. Every session also runs with the console's times and must give the same again.
#include "board.h"
#include "file3.h"
#include "file3_archive.h"
#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>

namespace {

using namespace services;
using services::tests::ArchiveFile;
using services::tests::MadeArchive;
using services::tests::load_request;
using services::tests::open_request;
using services::tests::request;

constexpr std::uint32_t ring_bytes = 0x2000, answer_number = 1, request_number = 1;
constexpr std::uint32_t region_bytes = 0x30000, region_for_copies = 0x20000; // the rest is for lists of pieces

struct Happened {
    enum class Kind { read, copy, command, region } kind;
    std::uint32_t a = 0, b = 0; // sector and count; address and size; number and size
    std::uint64_t sum = 0;
    std::vector<std::uint32_t> words; // of a command
    bool operator==(const Happened&) const = default;
};

std::uint64_t sum_of(View data) {
    std::uint64_t sum = 14695981039346656037u;
    for (const std::uint8_t byte : data) sum = (sum ^ byte) * 1099511628211u;
    return sum;
}

struct Batch {
    std::optional<std::uint32_t> during_read; // its number; otherwise when nothing more happens
    std::vector<std::pair<std::uint32_t, Bytes>> memory; // written before
    std::vector<Bytes> requests;
    std::size_t events_before = 0; // how much had happened, for the original's turn
};

// What both sides have in common: the ring's other end and the list of what happened.
class Side {
public:
    virtual ~Side() = default;
    std::vector<Happened> events;
    std::uint32_t reads = 0;
    std::uint32_t ring = 0;
    std::function<void()> during_read;

    void send(const Batch& batch) {
        for (const auto& [address, data] : batch.memory) write(address, data);
        std::uint32_t total = 0;
        for (const Bytes& packet : batch.requests) total += static_cast<std::uint32_t>(packet.size());
        // A batch is one command, so that both sides see all of it at once. If it does not fit, the rest of the ring
        // becomes a request that nobody knows.
        if (place_ + total > ring_bytes) {
            Bytes filler(16);
            put(filler, 0, ring_bytes - place_);
            write(ring + place_, filler);
            announce(ring + place_, ring_bytes - place_);
            place_ = 0;
        }
        const std::uint32_t begin = ring + place_;
        for (const Bytes& packet : batch.requests) {
            write(ring + place_, packet);
            place_ += static_cast<std::uint32_t>(packet.size());
        }
        place_ %= ring_bytes;
        announce(begin, total);
    }
    void saw_read(std::uint32_t sector, std::uint32_t count) {
        events.push_back({Happened::Kind::read, sector, count, 0, {}});
        ++reads;
        if (during_read) during_read();
    }
    void saw_copy(std::uint32_t address, View data) {
        events.push_back({Happened::Kind::copy, address, static_cast<std::uint32_t>(data.size()), sum_of(data), {}});
    }
    void saw_command(std::uint32_t number, View packet) {
        Happened event{Happened::Kind::command, number, static_cast<std::uint32_t>(packet.size()), 0, {}};
        for (std::size_t i = 0; i < packet.size(); i += 4) event.words.push_back(word(packet, i));
        if (number == File3::set_register) {
            if (event.words[0] == File3::buffer_sectors) ring = std::exchange(event.words[1], 0);
        } else {
            event.words[5] -= ring;
        }
        events.push_back(std::move(event));
    }
    virtual void set_register(std::uint32_t index, std::uint32_t value) = 0;

protected:
    virtual void write(std::uint32_t address, View data) = 0;
    virtual void announce(std::uint32_t address, std::uint32_t bytes) = 0;

private:
    std::uint32_t place_ = 0;
};

class Original final : public Side, public ps2x::iop::IopHost {
public:
    Original(const std::string& folder, File3::Format format) : folder_(folder), iop_(*this) {
        const std::string name = format == File3::Format::file ? "file.irx" : "file3.irx";
        if (iop_.loadModule(name).moduleId <= 0) throw std::runtime_error("cannot load " + name);
    }
    std::uint32_t allocate(std::uint32_t size) { return iop_.allocateMemory(size, 256); }
    void set_register(std::uint32_t index, std::uint32_t value) override {
        command(File3::set_register, words({index, value}), 0);
    }
    void write(std::uint32_t address, View data) override {
        if (!iop_.writeMemory(address, data.data(), data.size())) throw std::runtime_error("cannot write to the IOP");
    }
    void announce(std::uint32_t, std::uint32_t bytes) override { command(request_number, {}, bytes); }
    void run(std::uint64_t cycles) { iop_.runEeCycles(cycles); }
    void saw_region(std::uint32_t region) {
        Bytes data(region_bytes);
        (void)iop_.readMemory(region, data.data(), data.size());
        events.push_back({Happened::Kind::region, 0, 0, sum_of(data), {}});
    }

    bool readGuest(std::uint32_t, void*, std::size_t) const override { return true; }
    bool writeGuest(std::uint32_t address, const void* from, std::size_t size) override {
        saw_copy(address, View(static_cast<const std::uint8_t*>(from), size));
        return true;
    }
    bool zeroGuest(std::uint32_t, std::size_t) override { return true; }
    bool normalizeGuestAddress(std::uint32_t address, std::uint32_t& result) const override { result = address;
        return true; }
    std::uint32_t allocateIopHandle(ps2x::iop::IopHandleKind) override { return 0; }
    std::uint32_t allocateGuest(std::uint32_t, std::uint32_t) override { return 0; }
    void freeGuest(std::uint32_t) override {}
    void audioCommand(std::uint32_t, std::uint32_t, ps2x::iop::GuestBuffer, ps2x::iop::GuestBuffer) override {}
    std::string hostPath(ps2x::iop::HostPathKind) const override { return {}; }
    std::optional<bool> readDiscSectors(std::uint32_t sector, std::uint32_t count, void* to, std::size_t) override {
        MadeArchive::read(sector, count, static_cast<std::uint8_t*>(to));
        saw_read(sector, count);
        return true;
    }
    std::string translateGuestPath(std::string_view path) const override { return std::string(path); }
    std::uint64_t openHostFile(std::string_view path) override {
        std::ifstream file(folder_ + '/' + std::string(path), std::ios::binary);
        if (!file) return 0;
        module_ = {std::istreambuf_iterator<char>(file), {}};
        return 1;
    }
    bool hostFileSize(std::uint64_t, std::uint64_t& size) const override { size = module_.size(); return true; }
    bool readHostFile(std::uint64_t, std::uint64_t offset, void* to, std::size_t size, std::size_t& read) override {
        read = offset < module_.size() ? std::min<std::size_t>(size, module_.size() - offset) : 0;
        if (read) std::memcpy(to, &module_[offset], read);
        return true;
    }
    void closeHostFile(std::uint64_t) override {}
    std::int32_t memoryCard(const ps2x::iop::MemoryCardRequest&) override { return 0; }
    bool hasGuestFunction(std::uint32_t) const override { return false; }
    bool invokeGuestFunction(std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                             std::uint32_t*) override { return false; }
    bool sendSifCommand(std::uint32_t number, const void* packet, std::size_t size) override {
        saw_command(number, View(static_cast<const std::uint8_t*>(packet), size).subspan(16));
        return true;
    }
    void log(ps2x::iop::LogLevel level, std::string_view text) override {
        if (level >= ps2x::iop::LogLevel::Warning) std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()),
            text.data());
    }

private:
    void command(std::uint32_t number, View packet, std::uint32_t extra) {
        Bytes whole = words({static_cast<std::uint32_t>(16 + packet.size()) | extra << 8, 0, number, 0});
        whole.insert(whole.end(), packet.begin(), packet.end());
        if (!iop_.receiveSifCommand(whole.data(),
            whole.size())) throw std::runtime_error("the original took no command");
    }
    std::string folder_;
    std::vector<std::uint8_t> module_;
    ps2x::iop::IopSubsystem iop_;
};

class Ours final : public Side, public ae3::Outside {
public:
    Ours(File3::Format format, bool like_the_console)
        : board_(*this, timing(like_the_console)), drive_(board_), file3_(board_, drive_, {}, format) {}

    void place(std::uint32_t address, std::uint32_t size) {
        if (board_.heap().allocate(Heap::Place::at_address, size,
            address) != address) throw std::runtime_error("no such memory");
    }
    void set_register(std::uint32_t index, std::uint32_t value) override { file3_.command(File3::set_register,
        words({index, value}), 0, 0); }
    void write(std::uint32_t address, View data) override { std::ranges::copy(data, board_.memory(address,
        static_cast<std::uint32_t>(data.size())).begin()); }
    void announce(std::uint32_t address, std::uint32_t bytes) override {
        if (!file3_.command(request_number, {}, address, bytes)) throw std::runtime_error("FILE3 took no command");
    }
    // Until nothing more happens. False: it stopped with a message.
    bool run() {
        try {
            for (int i = 0; board_.next_event() != ~std::uint64_t{0}; ++i) {
                if (i > 1000000) throw std::runtime_error("no end");
                board_.run_to(board_.next_event());
                take();
            }
        } catch (const std::exception& e) {
            take();
            message = e.what();
            return false;
        }
        return true;
    }
    void saw_region(std::uint32_t region) {
        events.push_back({Happened::Kind::region, 0, 0, sum_of(board_.memory(region, region_bytes)), {}});
    }
    std::string message;

    std::uint32_t disc_sectors() override { return 1u << 20; }
    bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) override {
        take();
        MadeArchive::read(sector, count, to);
        saw_read(sector, count);
        return true;
    }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return {2006, 1, 1, 0, 0, 0}; }
    std::string card_folder(unsigned) override { return {}; }

private:
    static Timing timing(bool like_the_console) {
        Timing timing;
        timing.like_the_console = like_the_console;
        return timing;
    }
    void take() {
        for (const auto& event : board_.take_events()) {
            if (event.kind == ClockBoard::Event::Kind::copy) saw_copy(event.address, event.data);
            else saw_command(event.number, event.data);
        }
    }
    ClockBoard board_;
    Drive drive_;
    File3 file3_;
};

// Requests as the game sends them, and others. It knows the open files from the answers of our side.
class Player {
public:
    Player(File3::Format format, const MadeArchive& archive, Ours& side, std::uint32_t region, unsigned seed, bool strange)
        : format_(format), archive_(archive), side_(side), region_(region), random_(seed), strange_(strange), anywhere_(seed % 4 == 0) {}

    std::vector<Batch> batches;

    Batch batch(bool at_rest) {
        learn();
        Batch result;
        for (std::uint32_t k = 1 + below(at_rest ? 6 : 2); k; --k) add(result);
        if (at_rest) { // tells whether the ring is stuck behind a read that can never begin
            last_mark_ = ++ids_;
            result.requests.push_back(request(12, 0x700000, last_mark_, {}));
        } else {
            result.during_read = side_.reads;
        }
        result.events_before = side_.events.size();
        if (at_rest) sent_since_rest_ = 0;
        for (const Bytes& packet : result.requests) sent_since_rest_ += packet.size();
        batches.push_back(result);
        return result;
    }
    // The game never sends more than the ring holds; what was sent since the last rest is the most that can
    // still lie there.
    [[nodiscard]] bool ring_has_room() const { return sent_since_rest_ < ring_bytes / 2; }
    [[nodiscard]] bool stuck() const {
        return std::ranges::none_of(side_.events, [&](const Happened& event) {
            return event.kind == Happened::Kind::command && event.words.size() >= 8 && event.words[3] == last_mark_;
        });
    }
    std::uint32_t below(std::uint32_t end) { return static_cast<std::uint32_t>(random_()) % end; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }

private:
    struct Open {
        std::uint32_t size;
        std::uint32_t handle;
    };
    void learn() {
        for (; learned_ < side_.events.size(); ++learned_) {
            const Happened& event = side_.events[learned_];
            if (event.kind != Happened::Kind::command || event.words.size() < 8 || event.words[1] != 3) continue;
            const auto asked = asked_.find(event.words[3]);
            if (asked != asked_.end() && static_cast<std::int32_t>(event.words[4]) >= 0)
                open_.push_back({asked->second, event.words[4]});
        }
    }
    std::string path_of(const std::string& path) {
        const bool needs_slash = path.find('/') == std::string::npos && !chance(1); // the original hangs without it
        std::string result = needs_slash || chance(20) ? "/" + path : path;
        if (chance(5)) result = "//" + result;
        if (strange_ && chance(5)) result += 'x';
        if (strange_ && chance(3)) result += '/';
        if (strange_ && chance(3) && result.find('/', 2) != std::string::npos) result.insert(result.find('/', 2), "/");
        if (strange_ && chance(2)) result.clear();
        if (strange_ && chance(2) && result.size() > 1) result.pop_back();
        return result.empty() || result.find('/') == std::string::npos ? '/' + result : result;
    }
    std::uint32_t size_for(std::uint32_t file) {
        switch (below(6)) {
        case 0: return 1 + below(64);
        case 1: return (1 + below(16)) * 2048;
        case 2: return file;
        case 3: return below(file + 4000);
        case 4: return 1 + below(400000);
        default: return below(9000);
        }
    }
    void add(Batch& batch) {
        const std::uint32_t client = 0x600000 + below(16) * 16, id = ++ids_, main = 0x100000 + below(0x10000) * 16;
        const auto& file = archive_.files()[below(static_cast<std::uint32_t>(archive_.files().size()))];
        const auto directories = static_cast<std::uint32_t>(archive_.directories().size());
        const auto& directory = archive_.directories()[below(directories)];
        const Open* open = open_.empty() ? nullptr : &open_[below(static_cast<std::uint32_t>(open_.size()))];
        const std::uint32_t handle = !open || (strange_ && chance(4)) ? below(40) : open->handle;
        const std::uint32_t size = open ? open->size : 5000;
        const auto out = [&](Bytes packet) { batch.requests.push_back(std::move(packet)); };
        recent_.push_back({client, id});
        switch (const std::uint32_t kind = below(100); kind / 5) {
        case 0: case 1: case 2: {
            std::uint32_t from = 0, end = 0;
            if (chance(15)) {
                end = 1 + below(file.size + 5000);
                from = below(end) & (chance(70) ? ~2047u : ~0u);
                if (from > file.size) from = 0;
            } else if (chance(15)) {
                from = region_ + region_for_copies + (lists_++ % 256) * 64;
                Bytes list(64, 0x80);
                std::uint32_t sectors = file.size / 2048;
                for (std::size_t i = 0; i < 60 && sectors > 1; ++i) {
                    const std::uint32_t step = below(std::min(sectors, 100u));
                    list[i] = static_cast<std::uint8_t>(chance(60) ? step : 0u - step);
                    sectors -= step;
                }
                batch.memory.emplace_back(from, list);
            }
            asked_[id] = file.size;
            out(open_request(format_, client, id, 4, path_of(file.path), from, end));
            break;
        }
        case 3: case 4:
            out(request(4, client, id, {handle}));
            if (open && open->handle == handle) open_.erase(open_.begin() + (open - open_.data()));
            break;
        case 5: {
            const auto old = recent_[below(static_cast<std::uint32_t>(recent_.size()))];
            out(request(5, old.first, old.second, {}));
            break;
        }
        case 6: case 7: case 8: {
            const std::uint32_t from = strange_ && chance(3) ? 2 + below(3) : 0;
            // Anywhere: soon a place that is not in the buffer although the original
            // thinks so. The others go on longer.
            if (anywhere_) out(request(6, client, id, {handle, below(size + 1), from}));
            else out(request(6, client, id, {handle, chance(85) ? 0 : below(3000), chance(50)}));
            break;
        }
        case 9: case 10: case 11: case 12: case 13: case 14: {
            const bool second = chance(10);
            const std::uint32_t bytes = second ? below(region_for_copies - 0x8000) : size_for(size);
            out(request(7, client, id, {handle, second ? region_ + below(0x700) * 16 : main, bytes, second}));
            break;
        }
        case 15: out(request(8, client, id, {handle})); break;
        case 16: {
            const std::string path = path_of(chance(70) ? file.path : directory);
            out(request(9, client, id, {main, 4}, path, 24));
            break;
        }
        case 17:
            if (chance(60)) out(request(10, client, id, {main, chance(90) ? 200 : below(10), chance(80)
                ? 4096 : 200 + below(600), 4}, path_of(directory)));
            else if (strange_) out(request(chance(50) ? 14 + below(100) : below(2) * 2, client, id, {below(100),
                below(100)}));
            else out(request(chance(50) ? 1 : 12, client, id, {}));
            break;
        case 18: {
            const bool second = chance(20);
            const std::uint32_t from = chance(70) ? 0 : below(file.size + 1);
            const std::uint32_t bytes = second ? below(region_for_copies - 0x8000) : chance(80)
                ? file.size - from : size_for(file.size);
            out(load_request(client, id, {second ? region_ + below(0x700) * 16 : main, from, bytes, second}, 4,
                path_of(file.path)));
            break;
        }
        default: out(request(13, client, id, {handle, chance(40)})); break;
        }
    }

    File3::Format format_;
    const MadeArchive& archive_;
    Ours& side_;
    std::uint32_t region_;
    std::mt19937 random_;
    bool strange_, anywhere_;
    std::vector<Open> open_;
    std::map<std::uint32_t, std::uint32_t> asked_; // size of the file by the request's id
    std::vector<std::pair<std::uint32_t, std::uint32_t>> recent_;
    std::size_t learned_ = 0, sent_since_rest_ = 0;
    std::uint32_t ids_ = 0, lists_ = 0, last_mark_ = 0;
};

void print(const char* who, const std::vector<Happened>& events, std::size_t at) {
    if (at >= events.size()) { std::printf("  %s: nothing more\n", who); return; }
    static constexpr const char* names[] = {"read", "copy", "command", "region"};
    const Happened& event = events[at];
    std::printf("  %s: %s %x %x %016llx", who, names[static_cast<int>(event.kind)], event.a, event.b,
        static_cast<unsigned long long>(event.sum));
    for (const std::uint32_t value : event.words) std::printf(" %x", value);
    std::printf("\n");
}

struct Totals {
    std::size_t sessions = 0, different = 0, requests = 0, during_reads = 0, reads = 0, copies = 0, commands = 0,
        bytes = 0, stopped = 0, stuck = 0;
    std::map<std::uint32_t, std::size_t> kinds;
    std::map<std::string, std::size_t> messages;
};

MadeArchive make_archive(unsigned seed) {
    std::mt19937 random(seed);
    const auto below = [&](std::uint32_t end) { return static_cast<std::uint32_t>(random()) % end; };
    std::vector<ArchiveFile> files;
    std::set<std::string> names;
    static constexpr const char* parts[] = {"stage", "stage1", "st", "sound", "bgm", "a", "ab", "data", "x"};
    for (std::uint32_t i = 0; i < 60; ++i) {
        std::string path;
        for (std::uint32_t depth = below(4); depth; --depth) path += std::string(parts[below(std::size(parts))]) + '/';
        path += "file" + std::to_string(below(40)) + (below(2) ? ".bin" : ".dat");
        if (!names.insert(path).second) continue;
        std::uint32_t size = below(4) == 0 ? below(1500000) : below(4) ? below(60000) : below(3000);
        if (below(5) == 0) size &= ~2047u;
        files.push_back({path, 0, size});
    }
    return MadeArchive(files);
}

bool session(const std::string& folder, File3::Format format, unsigned seed, Totals& totals) {
    const MadeArchive archive = make_archive(seed);
    std::mt19937 random(seed);
    static constexpr std::uint32_t buffers[] = {128, 128, 128, 128, 64, 16, 31, 200, 7, 3};
    const std::uint32_t sectors = buffers[random() % std::size(buffers)];
    Original original(folder, format);
    const auto index_bytes = static_cast<std::uint32_t>(archive.index().size());
    const std::uint32_t index = original.allocate(index_bytes), region = original.allocate(region_bytes);
    if (std::getenv("SHOW")) std::printf("seed %u: index %x %x region %x sectors %u\n", seed, index, index_bytes,
        region, sectors);
    const std::array<std::uint32_t, 7> registers{MadeArchive::begin, index, answer_number, request_number, ring_bytes,
        sectors, 1};
    const auto connect = [&](auto& side) {
        side.write(index, archive.index());
        side.write(region, Bytes(region_bytes));
        for (std::uint32_t i = 0; i < registers.size(); ++i) side.set_register(File3::archive_sector + i, registers[i]);
    };

    // A copy is filled up to 16 bytes, so it can take along up to 15 bytes that the drive has not written. What the
    // memory held before is not the same on both sides: make it the same.
    const auto clear_buffer = [&](auto& side) { side.write(side.ring + ring_bytes, Bytes(sectors * 4096 + 16)); };

    // Ours first: its answers decide what is asked next.
    Ours ours(format, false);
    ours.place(index, index_bytes);
    ours.place(region, region_bytes);
    connect(ours);
    if (!ours.run() || ours.events.size() != 2) throw std::runtime_error("our FILE3 does not begin: " + ours.message);
    clear_buffer(ours);
    Player player(format, archive, ours, region, seed, seed % 3 != 0);
    ours.during_read = [&] { if (player.chance(15) && player.ring_has_room()) ours.send(player.batch(false)); };
    const std::size_t steps = 40 + random() % 80;
    bool alive = true;
    std::size_t events_at_rest = 2, batches_at_rest = 0;
    for (std::size_t i = 0; i < steps && alive; ++i) {
        ours.send(player.batch(true));
        alive = ours.run();
        if (alive) {
            ours.saw_region(region);
            events_at_rest = ours.events.size();
            batches_at_rest = player.batches.size();
        }
        if (!alive) { ++totals.stopped; ++totals.messages[ours.message]; }
        else if (player.stuck()) { ++totals.stuck; alive = false; ours.message = "stuck"; }
    }
    // Where ours stops with a message, the original does something endless. Compare up to the rest before that.
    if (!alive && ours.message != "stuck") {
        ours.events.resize(events_at_rest);
        player.batches.resize(batches_at_rest);
    }

    const auto during = [&](Side& side, std::size_t& next) {
        return [&] {
            while (next < player.batches.size()
                && player.batches[next].during_read == side.reads) side.send(player.batches[next++]);
        };
    };

    // The same requests for the original, each when the same things have happened.
    connect(original);
    for (int i = 0; i < 100 && original.events.size() < 2; ++i) original.run(1000000);
    // ps2xIOP puts its own things right behind a block; the console's memory comes in units of 256 bytes, which leaves
    // a gap.
    (void)original.allocate(256);
    clear_buffer(original);
    std::size_t next = 0;
    original.during_read = during(original, next);
    const auto same_so_far = [&](Side& side) {
        for (std::size_t i = 0; i < std::min(side.events.size(), ours.events.size()); ++i)
            if (!(side.events[i] == ours.events[i])) return false;
        return true;
    };
    const auto until = [&](std::size_t count) {
        for (int quiet = 0; original.events.size() < count && quiet < 60;) {
            const std::size_t before = original.events.size();
            original.run(400000);
            quiet = original.events.size() == before ? quiet + 1 : 0;
        }
        original.run(1500000); // whatever it does that ours has not done
    };
    bool good = true;
    while (next < player.batches.size() && good) {
        const Batch& batch = player.batches[next];
        if (batch.during_read) { good = false; break; } // the read during which it came never was
        ++next;
        original.send(batch);
        // The next rest: the place of the next look at the region.
        const auto rest = std::find_if(ours.events.begin() + static_cast<std::ptrdiff_t>(batch.events_before),
            ours.events.end(),
                                       [](const Happened& event) { return event.kind == Happened::Kind::region; });
        until(static_cast<std::size_t>(rest - ours.events.begin()));
        if (rest != ours.events.end()) original.saw_region(region);
        good = same_so_far(original);
    }
    good = good && same_so_far(original) && original.events.size() == ours.events.size();
    if (!good) {
        std::size_t at = 0;
        while (at < ours.events.size() && at < original.events.size() && ours.events[at] == original.events[at]) ++at;
        std::printf("seed %u, %u sectors: different at %zu of %zu/%zu, batch %zu\n", seed, sectors, at,
            original.events.size(), ours.events.size(), next);
        for (std::size_t i = at >= 4 ? at - 4 : 0; i < at + 3; ++i) {
            print("original", original.events, i);
            print("ours    ", ours.events, i);
        }
        for (std::size_t i = next >= 3 ? next - 3 : 0; i < std::min(next + 1, player.batches.size()); ++i)
            for (const Bytes& packet : player.batches[i].requests) {
                std::printf("  batch %zu%s:", i, player.batches[i].during_read ? " during a read" : "");
                for (std::size_t k = 4; k < 32; k += 4) std::printf(" %x", word(packet, k));
                std::printf(" %s\n", text(packet, 32, 200).c_str());
            }
    }

    // The same with the console's times.
    Ours slow(format, true);
    slow.place(index, index_bytes);
    slow.place(region, region_bytes);
    connect(slow);
    bool running = slow.run();
    clear_buffer(slow);
    next = 0;
    slow.during_read = during(slow, next);
    while (next < player.batches.size() && running && !player.batches[next].during_read) {
        slow.send(player.batches[next++]);
        running = slow.run();
        slow.saw_region(region);
    }
    if (slow.events != ours.events) {
        std::printf("seed %u: the console's times change the order\n", seed);
        good = false;
    }

    ++totals.sessions;
    totals.different += !good;
    for (const Batch& batch : player.batches) {
        totals.requests += batch.requests.size();
        totals.during_reads += batch.during_read ? batch.requests.size() : 0;
        for (const Bytes& packet : batch.requests) ++totals.kinds[std::min(word(packet, 4), 14u)];
    }
    for (const Happened& event : ours.events) {
        totals.reads += event.kind == Happened::Kind::read;
        totals.commands += event.kind == Happened::Kind::command;
        if (event.kind == Happened::Kind::copy) { ++totals.copies; totals.bytes += event.b; }
    }
    return good;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: compare_file3 <folder with file3.irx or file.irx> [number of sessions] [first seed]\n");
        return 2;
    }
    const int count = argc > 2 ? std::atoi(argv[2]) : 50, first = argc > 3 ? std::atoi(argv[3]) : 1;
    const auto format = std::ifstream(std::string(argv[1]) + "/file.irx") ? File3::Format::file : File3::Format::file3;
    std::printf("%s\n", format == File3::Format::file ? "file.irx" : "file3.irx");
    Totals totals;
    try {
        for (int i = 0; i < count && totals.different < 5; ++i)
            session(argv[1], format, static_cast<unsigned>(first + i), totals);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "compare_file3: %s\n", e.what());
        return 1;
    }
    std::printf("%zu sessions, %zu requests (%zu in the middle of a read), %zu reads of the disc, %zu copies "
                "with %zu bytes, %zu commands\n",
                totals.sessions, totals.requests, totals.during_reads, totals.reads, totals.copies, totals.bytes,
                    totals.commands);
    std::printf("requests by number:");
    for (const auto& [number, times] : totals.kinds) std::printf(" %u:%zu", number, times);
    std::printf("\n%zu sessions ended with a message, %zu behind a read that can never begin\n", totals.stopped,
        totals.stuck);
    for (const auto& [message, times] : totals.messages) std::printf("  %zu x %s\n", times, message.c_str());
    std::printf("%zu sessions with differences\n", totals.different);
    return totals.different != 0;
}
