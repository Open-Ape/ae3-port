// Compares the memory card service with the original modules, which run in ps2xIOP with a card in memory. Both get the
// same calls; the answers, the copies into the main memory and their order have to be the same.
//
//   compare_cards <folder with sio2man.irx, mcman.irx and mcserv.irx> [seeds] [first seed]
#include "board.h"
#include "cards.h"

#include "iop_external.h" // ps2xIOP/src
#include "ps2x/iop/card_resident.h"
#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_subsystem.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

// --- The original --------------------------------------------------

namespace original {

using Bytes = std::vector<std::uint8_t>;

struct Write {
    std::uint32_t address;
    Bytes data;
};

// The random numbers and the cipher of the card's login, and the clock. Both sides of the login use the same cipher, so
// that any function does which can be undone; this one changes nothing.
struct Values final : ps2x::iop::detail::ExternalValues {
    Values() { active = this; }
    ~Values() { active = nullptr; }
    std::uint8_t clock[8]{};
    std::uint8_t counter = 0;
    void exchange(const char* name, bool& ok, void* data, std::size_t size) noexcept override {
        if (!std::strcmp(name, "random"))
            for (std::size_t i = 0; i < size; ++i) static_cast<std::uint8_t*>(data)[i] = ++counter;
        if (!std::strcmp(name, "clock")) std::memcpy(data, clock, std::min(size, sizeof clock));
        ok = true;
    }
};

struct Store final : ps2x::iop::CardStore {
    Bytes bytes = Bytes(ps2x::iop::nand::imageSize, 0xFF);
    Error programPage(ps2x::iop::nand::PageIndex page,
                      std::span<const std::uint8_t, ps2x::iop::nand::pageSize> after) noexcept override {
        std::ranges::copy(after, bytes.data() + page.offset());
        return Error::None;
    }
    Error eraseBlock(ps2x::iop::nand::BlockIndex block) noexcept override {
        std::fill_n(bytes.data() + block.offset(), ps2x::iop::nand::blockSize, std::uint8_t{0xFF});
        return Error::None;
    }
    Error readPage(ps2x::iop::nand::PageIndex page, std::span<std::uint8_t,
            ps2x::iop::nand::pageSize> out) noexcept override {
        std::copy_n(bytes.data() + page.offset(), out.size(), out.data());
        return Error::None;
    }
};

class Host final : public ps2x::iop::IopHost {
public:
    explicit Host(std::string folder) : memory(4u << 20), folder_(std::move(folder)) {}

    Bytes memory; // of the main processor
    std::vector<Write> writes;

    bool readGuest(std::uint32_t address, void* to, std::size_t size) const override {
        if (address > memory.size() || size > memory.size() - address) return false;
        std::memcpy(to, memory.data() + address, size);
        return true;
    }
    bool writeGuest(std::uint32_t address, const void* from, std::size_t size) override {
        if (address > memory.size() || size > memory.size() - address) return false;
        const auto* bytes = static_cast<const std::uint8_t*>(from);
        std::memcpy(memory.data() + address, from, size);
        writes.push_back({address, Bytes(bytes, bytes + size)});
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
        if (level >= ps2x::iop::LogLevel::Warning && quiet == false)
            std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
    }
    bool quiet = false;

private:
    std::string folder_;
    std::map<std::uint64_t, Bytes> files_;
    std::uint64_t handles_ = 0;
};

class Console {
public:
    static constexpr std::uint32_t sent_at = 0x100000, answer_at = 0x200000;

    explicit Console(const std::string& modules) : host(modules), iop_(host) {
        if (!iop_.setResident(ps2x::iop::cardResident())) throw std::runtime_error("no secrman");
        for (const char* name : {"sio2man.irx", "mcman.irx", "mcserv.irx"})
            if (iop_.loadModule(name).moduleId <= 0) throw std::runtime_error(std::string("cannot load ") + name);
        iop_.runEeCycles(1000000);
    }

    void insert(unsigned port, Store* store) { iop_.mountCard(port, store); }

    // What was written into the main processor's memory; the answer is the last one.
    std::vector<Write> call(std::uint32_t function, const Bytes& sent, std::uint32_t answer_size) {
        std::memcpy(&host.memory[sent_at], sent.data(), sent.size());
        host.writes.clear();
        ps2x::iop::RpcRequest request;
        request.sid = 0x80000400;
        request.function = function;
        request.send = {sent_at, static_cast<std::uint32_t>(sent.size())};
        request.receive = {answer_at, answer_size};
        if (!iop_.handleRpc(request).handled) throw std::runtime_error("the call was not taken");
        for (int i = 0; i < 100000 && (host.writes.empty() || host.writes.back().address != answer_at); ++i)
            iop_.runEeCycles(10000);
        return std::move(host.writes);
    }

    Values values;
    Host host;

private:
    ps2x::iop::IopSubsystem iop_;
};

} // namespace original

namespace {

// --- Ours --------------------------------------------------

class World final : public ae3::Outside {
public:
    explicit World(const original::Bytes& main_memory) : main_memory_(main_memory) {}
    std::string cards[2];
    ae3::DateTime time{2005, 11, 25, 23, 34, 12};

    std::uint32_t disc_sectors() override { return 0; }
    bool read_disc(std::uint32_t, std::uint32_t, std::uint8_t*) override { return false; }
    ae3::Pad pad(unsigned) override { return {}; }
    void rumble(unsigned, bool, std::uint8_t) override {}
    ae3::DateTime now() override { return time; }
    std::string card_folder(unsigned slot) override { return cards[slot]; }
    bool read_main(std::uint32_t address, std::span<std::uint8_t> to) override {
        std::copy_n(main_memory_.begin() + address, to.size(), to.begin());
        return true;
    }

private:
    const original::Bytes& main_memory_;
};

services::Timing at_once() {
    services::Timing timing;
    timing.like_the_console = false;
    return timing;
}

class Ours {
public:
    explicit Ours(original::Bytes& main_memory) : world(main_memory), board_(world, at_once()), cards_(board_) {}
    std::vector<original::Write> call(std::uint32_t function, const original::Bytes& sent, std::uint32_t answer_size) {
        const std::uint32_t number = ++calls_;
        board_.expect(number, answer_size);
        cards_.call(services::Cards::server, function, sent, answer_size, number);
        while (board_.next_event() != ~std::uint64_t{0}) board_.run_to(board_.next_event());
        std::vector<original::Write> result;
        for (services::ClockBoard::Event& event : board_.take_events()) {
            const bool answer = event.kind == services::ClockBoard::Event::Kind::answer;
            result.push_back({answer ? original::Console::answer_at : event.address, std::move(event.data)});
        }
        return result;
    }
    World world;

private:
    services::ClockBoard board_;
    services::Cards cards_;
    std::uint32_t calls_ = 0;
};

// --- Both --------------------------------------------------

struct Counts {
    std::uint64_t calls = 0, copies = 0, bytes = 0, differences = 0;
    std::map<std::int32_t, std::uint64_t> answers; // how often each error came
};

namespace fs = std::filesystem;

class Pair {
public:
    static constexpr std::uint32_t edges_at = 0x3000, table_at = 0x8000, path_at = 0x7000, data_at = 0x20000,
            info_at = 0x4000,
                                   data_size = 0x40000;

    Pair(const std::string& modules, const fs::path& folder, unsigned seed, Counts& counts)
        : random(seed), console(modules), ours(console.host.memory), counts_(counts), folder_(folder), seed_(seed) {
        for (std::uint32_t i = 0; i < data_size; ++i)
            console.host.memory[data_at + i] = static_cast<std::uint8_t>(random());
        (void)by_handle(0xFE, {});
    }

    std::uint32_t below(std::uint32_t end) { return static_cast<std::uint32_t>(random()) % end; }
    bool chance(std::uint32_t percent) { return below(100) < percent; }

    void insert(unsigned port, bool in) {
        console.insert(port, in ? &stores_[port] : nullptr);
        ours.world.cards[port] = in ? (folder_ / ("card" + std::to_string(port))).string() : std::string();
    }

    std::int32_t by_handle(std::uint32_t function, std::vector<std::uint32_t> fields,
            const original::Bytes& with = {}) {
        original::Bytes sent(48);
        if (!fields.empty()) std::memcpy(sent.data(), fields.data(), fields.size() * 4);
        std::copy(with.begin(), with.end(), sent.begin() + 32);
        return call(function, sent, chance(10) || function == 0xFE ? 12 : 4);
    }
    std::int32_t by_name(std::uint32_t function, int port, int slot, std::uint32_t flags, int most, std::uint32_t table,
                         const std::string& name) {
        original::Bytes sent(1044);
        const std::uint32_t head[5] = {static_cast<std::uint32_t>(port), static_cast<std::uint32_t>(slot), flags,
                                       static_cast<std::uint32_t>(most), table};
        std::memcpy(sent.data(), head, sizeof head);
        std::memcpy(sent.data() + 20, name.data(), name.size());
        what_ = name;
        const std::int32_t result = call(function, sent, 4);
        what_.clear();
        return result;
    }

    std::int32_t info(int port = 0, int slot = 0, std::uint32_t wants = 7) {
        return by_handle(1, {0, static_cast<std::uint32_t>(port), static_cast<std::uint32_t>(slot), wants & 1, wants
                >> 1 & 1, wants >> 2 & 1, 0, info_at});
    }
    std::int32_t open(const std::string& name, std::uint32_t flags, int port = 0) { return by_name(2, port, 0, flags,
            0, 0, name); }
    std::int32_t make_folder(const std::string& name) { return open(name, 0x40); }
    std::int32_t close(int file) { return by_handle(3, {static_cast<std::uint32_t>(file)}); }
    std::int32_t seek(int file, int offset, int origin) {
        return by_handle(4, {static_cast<std::uint32_t>(file), 0, 0, 0, static_cast<std::uint32_t>(offset),
                static_cast<std::uint32_t>(origin)});
    }
    std::int32_t read(int file, std::uint32_t to, std::uint32_t size) {
        return by_handle(5, {static_cast<std::uint32_t>(file), 0, 0, size, 0, 0, to, edges_at});
    }
    // Splits as the library does.
    std::int32_t write(int file, std::uint32_t from, std::uint32_t size) {
        const std::uint32_t inside = size <= 16 ? size : ((from - 1) & ~15u) - (from - 16);
        const auto begin = console.host.memory.begin() + from;
        return by_handle(6, {static_cast<std::uint32_t>(file), 0, 0, size - inside, 0, inside, size <= 16 ? 0
                : from + inside, 0},
                         original::Bytes(begin, begin + inside));
    }
    std::int32_t list(const std::string& name, int most = 40, std::uint32_t flags = 0) { return by_name(13, 0, 0,
            flags, most, table_at, name); }
    std::int32_t set(const std::string& name, std::uint32_t flags, const original::Bytes& information) {
        std::copy(information.begin(), information.end(), console.host.memory.begin() + 0x6000);
        return by_name(14, 0, 0, flags, 0, 0x6000, name);
    }

    void check_all() {
        info();
        list("/*", 100);
        for (const char* name : {"/DIR/*", "/SAVE/*", "/BISCPS-15096-GAME/*"}) list(name, 100);
    }

    std::mt19937 random;
    original::Console console;
    Ours ours;

private:
    std::int32_t call(std::uint32_t function, const original::Bytes& sent, std::uint32_t answer_size) {
        if (chance(30)) { // time goes on, by itself and now and then by years
            ae3::DateTime& time = ours.world.time;
            time = {2000 + static_cast<int>(below(100)), 1 + static_cast<int>(below(12)),
                    1 + static_cast<int>(below(28)),
                    static_cast<int>(below(24)), static_cast<int>(below(60)), static_cast<int>(below(60))};
        }
        const ae3::DateTime& time = ours.world.time;
        const auto decimal = [](int value) { return static_cast<std::uint8_t>(value / 10 * 16 + value % 10); };
        const std::uint8_t clock[8] = {0, decimal(time.second), decimal(time.minute), decimal(time.hour), 0,
                decimal(time.day),
                                       decimal(time.month), decimal(time.year % 100)};
        std::memcpy(console.values.clock, clock, sizeof clock);

        auto mine = ours.call(function, sent, answer_size); // first: it reads the same main memory
        auto theirs = console.call(function, sent, answer_size);
        ++counts_.calls;
        std::int32_t result = 0;
        if (!theirs.empty()) std::memcpy(&result, theirs.back().data.data(), 4);
        if (result < 0) ++counts_.answers[result];
        hide_leftovers(function, sent, result, mine);
        hide_leftovers(function, sent, result, theirs);
        const bool same = std::ranges::equal(mine, theirs, [](const original::Write& a, const original::Write& b) {
            return a.address == b.address && a.data == b.data;
        });
        for (const original::Write& it : theirs) ++counts_.copies, counts_.bytes += it.data.size();
        if (!same) {
            ++counts_.differences;
            if (counts_.differences <= 12) {
                std::printf("seed %u: call %llu, function 0x%x \"%s\"", seed_,
                        static_cast<unsigned long long>(counts_.calls), function, what_.c_str());
                for (std::size_t i = 0; i < 32; i += 4) std::printf(" %d", services::get<std::int32_t>(sent, i));
                show("\n  original", theirs);
                show("\n  ours    ", mine);
                for (std::size_t i = 0; i < std::min(mine.size(), theirs.size()); ++i)
                    for (std::size_t at = 0; at < std::min(mine[i].data.size(), theirs[i].data.size()); ++at)
                        if (mine[i].data[at] != theirs[i].data[at]) {
                            std::printf("\n  first at %zu of copy %zu: %02x, ours %02x", at, i, theirs[i].data[at],
                                    mine[i].data[at]);
                            break;
                        }
                std::printf("\n");
            }
        }
        return result;
    }

    static void show(const char* who, const std::vector<original::Write>& writes) {
        std::printf("%s:", who);
        for (const original::Write& it : writes) {
            std::printf(" [%x+%zu", it.address, it.data.size());
            for (std::size_t i = 0; i < it.data.size() && i < (it.data.size() == 64 ? 40 : 16); ++i)
                std::printf(i % 4 ? "%02x" : " %02x", it.data[i]);
            std::printf("]");
        }
    }

    // Parts of two blocks are whatever was on the original's stack.
    static void hide_leftovers(std::uint32_t function, const original::Bytes& sent, std::int32_t result,
            std::vector<original::Write>& writes) {
        for (original::Write& it : writes) {
            if (it.data.size() != 192) continue;
            original::Bytes clean(192);
            const auto keep = [&](std::size_t at,
                    std::size_t size) { std::copy_n(it.data.begin() + static_cast<std::ptrdiff_t>(at), size,
                            clean.begin() + static_cast<std::ptrdiff_t>(at)); };
            if (function == 1) {
                if (services::word(sent, 20)) keep(0, 4);
                if (services::word(sent, 16) || result < -1) keep(4, 4);
                if (services::word(sent, 12) || result < -1) keep(144, 4);
            } else {
                keep(0, 16);
                keep(16, std::min<std::size_t>(services::word(it.data, 0), 64));
                keep(80, std::min<std::size_t>(services::word(it.data, 4), 64));
            }
            it.data = clean;
        }
    }

    original::Store stores_[2];
    Counts& counts_;
    fs::path folder_;
    unsigned seed_;
    std::string what_;
};

// --- What is called --------------------------------------------------

// As the game does it: looks at the card, formats it, makes its folder, saves and loads.
void game(Pair& both) {
    const std::string folder = "BISCPS-15096-GAME";
    both.info();
    both.insert(0, true);
    both.info();
    both.info();
    both.by_handle(0x10, {0, 0, 0});
    both.info();
    both.list("/*");
    both.make_folder("/" + folder);
    for (int round = 0; round < 6; ++round) {
        for (const char* name : {"icon.sys", "ape.ico", "BISCPS-15096-G00", "BISCPS-15096-G01"}) {
            if (both.chance(30)) continue;
            const std::uint32_t size = name[0] == 'i' ? 964 : name[0] == 'a' ? 30000 : 0x2800;
            const int file = both.open("/" + folder + "/" + name, 0x202);
            both.write(file, Pair::data_at + both.below(0x10000), size);
            both.info();
            both.close(file);
        }
        both.list("/" + folder + "/*");
        for (const char* name : {"BISCPS-15096-G00", "BISCPS-15096-G01"}) {
            const int file = both.open("/" + folder + "/" + name, 1);
            both.read(file, 0x100040 + 0x100 * both.below(4) + 0x80000, 0x2800);
            both.close(file);
        }
    }
    both.by_name(15, 0, 0, 0, 0, 0, "/" + folder + "/BISCPS-15096-G00");
    both.by_name(15, 0, 0, 0, 0, 0, "/" + folder);
    both.check_all();
}

std::string any_name(Pair& both) {
    static const char* const folders[] = {"/", "/", "/DIR/", "/DIR/", "/SAVE/", "", "", "/DIR/../", "../", "./",
            "/NONE/", "/A/", "/DIR//", "/DIR/./"};
    static const char* const names[] = {"A", "B", "C", "DIR", "SAVE", "a", "FILE.TXT", "A.B.C.D", ".", "..", "...",
            "..X", ".X", "", "A/", "DIR/", "A B", "con", "%41",
                                        "NAME-OF-31-CHARACTERS-123456789", "NAME-OF-32-CHARACTERS-1234567890",
                                                "A-NAME-THAT-IS-MUCH-TOO-LONG-FOR-THE-CARD", "*", "?", "A*",
                                        "\x83\x5C\x81\x40", "\x01", "ICON.SYS", "X1", "X2", "X3", "X4", "X5", "X6",
                                                "X7"};
    return std::string(folders[both.below(std::size(folders))]) + names[both.below(std::size(names))];
}

std::string any_pattern(Pair& both) {
    static const char* const patterns[] = {"*", "*", "*", "?", "??", "A*", "*A", "*.*", "*1", "X?", "*?", "?*", "A?B",
            "D*R", "*R*", "A", "", "DIR", "??????", "*I*I*", "N*9", "*S*S"};
    static const char* const folders[] = {"/", "/", "/DIR/", "/SAVE/", "", "/DIR/../", "/A/", "/NONE/", "./", "/DIR",
            "//"};
    return std::string(folders[both.below(std::size(folders))]) + patterns[both.below(std::size(patterns))];
}

void anything(Pair& both) {
    if (both.chance(50)) both.info();
    if (both.chance(30)) both.open("/A", 1);
    both.insert(0, true);
    if (both.chance(50)) both.open("/A", 0x202);
    both.info();
    if (both.chance(50)) both.list("/*");
    both.by_handle(0x10, {0, 0, 0});
    both.make_folder("/DIR");
    both.make_folder("/SAVE");
    bool may_write[4] = {true, true, true, true}; // false where the position lies behind the end of the file
    for (int i = 0; i < 400; ++i) {
        const int file = both.chance(90) ? static_cast<int>(both.below(3)) : static_cast<int>(both.below(8)) - 3;
        const std::uint32_t kind = both.below(100);
        if (kind < 24) {
            static constexpr std::uint32_t flags[] = {1, 1, 2, 3, 0x202, 0x202, 0x203, 0x200, 0x40, 0x40, 0, 0x201,
                    0x100, 0x1202, 0x2202, 0x840, 0x240};
            const int opened = both.open(any_name(both), flags[both.below(std::size(flags))]);
            if (opened >= 0 && opened < 3) may_write[opened] = true;
        } else if (kind < 34) {
            both.close(file);
        } else if (kind < 48) {
            if (file < 0 || may_write[file & 3])
                both.write(file, Pair::data_at + both.below(0x10000), both.chance(60) ? both.below(100)
                        : both.chance(80) ? both.below(5000) : both.below(30000));
        } else if (kind < 62) {
            both.read(file, 0x120000 + both.below(300), both.chance(50) ? both.below(200) : both.below(20000));
        } else if (kind < 68) {
            const int place = both.seek(file, static_cast<int>(both.below(6000)) - 1000,
                    static_cast<int>(both.below(4)));
            const int size = both.seek(file, 0, 2);
            if (place >= 0 && size >= 0 && both.chance(80)) both.seek(file, place, 0);
            if (file >= 0) may_write[file & 3] = place <= size || both.seek(file, 0, 1) <= size;
        } else if (kind < 71) {
            both.by_handle(10, {static_cast<std::uint32_t>(file)});
        } else if (kind < 76) {
            both.list(any_pattern(both), both.chance(80) ? 30 : static_cast<int>(both.below(5)) - 1, 0);
        } else if (kind < 78) {
            both.list(any_pattern(both), static_cast<int>(both.below(3)), both.below(3));
            both.list(any_pattern(both), 30, 1);
        } else if (kind < 82) {
            both.by_name(12, 0, 0, 0, 0, Pair::path_at, any_name(both));
        } else if (kind < 88) {
            both.by_name(15, 0, 0, 0, 0, 0, any_name(both));
        } else if (kind < 93) {
            original::Bytes information(64);
            for (std::uint8_t& byte : information) byte = static_cast<std::uint8_t>(both.random());
            if (both.chance(80)) information[20] |= 7; // mostly readable afterwards
            const std::string name = any_name(both);
            const std::string new_name = both.chance(80) ? name.substr(name.rfind('/') + 1) : name;
            std::fill(information.begin() + 32, information.end(), std::uint8_t{0});
            std::copy_n(new_name.begin(), std::min<std::size_t>(new_name.size(), 32), information.begin() + 32);
            both.set(any_name(both), both.chance(90) ? both.below(32) : both.below(0x400), information);
        } else if (kind < 95) {
            both.by_name(18, 0, 0, 0, 0, 0, both.chance(50) ? any_name(both) : "/DIR");
        } else if (kind < 96) {
            both.by_handle(20, {0, 0, 0, 0, 0, both.below(140)});
        } else if (kind < 98) {
            both.info(static_cast<int>(both.below(2)), static_cast<int>(both.below(4)), both.below(8));
        } else if (kind < 99) {
            both.by_handle(21, {0, both.below(2)});
        } else if (both.chance(40)) { // the card is pulled out, and comes back
            for (int each = 0; each < 3; ++each) both.close(each);
            both.insert(0, false);
            if (both.chance(50)) both.open("/A", 1);
            both.info();
            both.insert(0, true);
            if (both.chance(50)) both.open("/A", 1);
            both.info();
        } else if (both.chance(30)) {
            both.by_handle(0x10, {0, 0, 0});
            both.make_folder("/DIR");
        }
        if (both.chance(30)) both.info();
    }
    both.check_all();
    for (int file = 0; file < 3; ++file) both.close(file);
    both.check_all();
}

// A card that gets full, in the middle of a file and where there is only room for a part of what a call needs.
void full(Pair& both) {
    both.insert(0, true);
    both.info();
    both.by_handle(0x10, {0, 0, 0});
    both.make_folder("/DIR");
    const int big = both.open("/DIR/BIG", 0x202);
    const std::uint32_t leave = both.below(12);
    std::uint32_t left = (7996 - leave) * 1024;
    while (left) {
        const std::uint32_t piece = std::min(left, Pair::data_size);
        both.write(big, Pair::data_at, piece);
        left -= piece;
    }
    both.info();
    for (int i = 0; i < 8; ++i) {
        const std::string name = "/DIR/F" + std::to_string(i);
        const int file = both.open(name, 0x202);
        both.info();
        both.write(file, Pair::data_at + i, both.below(6000));
        both.info();
        both.close(file);
        both.make_folder("/D" + std::to_string(i));
        both.info();
        both.list("/*");
        both.list("/DIR/*");
    }
    both.close(big);
    both.by_name(15, 0, 0, 0, 0, 0, "/DIR/F0");
    const int file = both.open("/DIR/BIG", 2);
    both.seek(file, 0, 2);
    both.write(file, Pair::data_at, 9000);
    both.info();
    both.by_name(15, 0, 0, 0, 0, 0, "/DIR/BIG");
    both.check_all();
}

// Rare things, one after the other.
void special(Pair& both) {
    both.insert(0, true);
    both.info();
    for (const char* name : {"/", "/A", ""}) {
        both.open(name, 0x202);
        both.list(name);
        both.by_name(12, 0, 0, 0, 0, Pair::path_at, name);
        both.by_name(15, 0, 0, 0, 0, 0, name);
        both.by_name(18, 0, 0, 0, 0, 0, name);
    }
    both.by_handle(0x10, {0, 0, 0});
    const int gap = both.open("/GAP", 0x203);
    both.write(gap, Pair::data_at, 5);
    both.seek(gap, 5000, 0);
    both.write(gap, Pair::data_at, 100); // the bytes in between are those of erased memory
    both.seek(gap, 0, 0);
    both.read(gap, 0x120000, 6000);
    both.info();
    // Opening to write from the beginning, while another one reads: the original loses all open files.
    both.close(gap);
    both.open("/GAP", 1);
    const int other = both.open("/OTHER", 0x202);
    both.open("/GAP", 0x202);
    both.write(other, Pair::data_at, 10);
    both.list("/*");
    for (int i = 0; i < 4; ++i) both.open("/GAP", 1);
    for (int i = 0; i < 3; ++i) both.close(i);
    for (int i = 0; i < 30; ++i) {
        const int file = both.open("/F" + std::to_string(i), 0x200);
        both.close(file);
    }
    both.info();
    for (int i = 0; i < 30; i += 3) both.by_name(15, 0, 0, 0, 0, 0, "/F" + std::to_string(i));
    both.info();
    both.by_name(18, 0, 0, 0, 0, 0, "/");
    both.list("/*", 100);
    both.list("/*", -1);
    both.list("/F1", 100);
    both.list("/F1*", 3);
    both.list("/F2*", 100, 1); // goes on, with another pattern
    for (const std::uint32_t slot : {1u, 2u, 3u}) {
        both.info(0, static_cast<int>(slot));
        both.by_name(2, 0, static_cast<int>(slot), 1, 0, 0, "/GAP");
        both.by_handle(0x10, {0, 0, slot});
        both.by_handle(0x11, {0, 0, slot});
    }
    both.info(1);
    both.insert(1, true); // two cards
    both.info(1);
    both.by_handle(0x10, {0, 1, 0});
    const int first = both.open("/GAP", 1), second = both.open("/GAP", 0x202, 1);
    both.write(second, Pair::data_at, 3000);
    both.read(first, 0x120000, 3000);
    both.insert(1, false);
    both.write(second, Pair::data_at, 10);
    both.read(first, 0x120000, 3000);
    both.info(1);
    both.info(0);
    both.by_handle(0x11, {0, 0, 0});
    both.list("/*");
    both.info();
    both.info();
    both.by_handle(0x10, {0, 0, 0});
    both.info();
    both.list("/*");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: compare_cards <folder with sio2man.irx, mcman.irx and mcserv.irx> "
                             "[seeds] [first seed]\n");
        return 2;
    }
    const unsigned seeds = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 20;
    const unsigned first = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1;
    const fs::path folder = fs::temp_directory_path() / ("compare_cards_" + std::to_string(std::random_device{}()));
    std::uint64_t differences = 0;
    try {
        struct Scenario {
            const char* name;
            void (*run)(Pair&);
            unsigned runs;
        };
        for (const Scenario& it : {Scenario{"game", game, seeds}, {"special", special, 3},
                {"full card", full, std::min(seeds, 6u)}, {"anything", anything, seeds}}) {
            Counts counts;
            for (unsigned seed = first; seed < first + it.runs; ++seed) {
                const fs::path here = folder / (std::string(1, it.name[0]) + std::to_string(seed));
                Pair both(argv[1], here, seed, counts);
                it.run(both);
                std::error_code error;
                fs::remove_all(here, error);
            }
            std::printf("%-10s %u runs, %llu calls, %llu copies and answers, %llu bytes: %llu differences; errors",
                    it.name, it.runs,
                        static_cast<unsigned long long>(counts.calls), static_cast<unsigned long long>(counts.copies),
                        static_cast<unsigned long long>(counts.bytes),
                                static_cast<unsigned long long>(counts.differences));
            for (const auto& [error, times] : counts.answers)
                std::printf(" %d:%llu", error, static_cast<unsigned long long>(times));
            std::printf("\n");
            std::fflush(stdout);
            differences += counts.differences;
        }
    } catch (const std::exception& e) {
        std::printf("stopped: %s\n", e.what());
        ++differences;
    }
    std::error_code error;
    fs::remove_all(folder, error);
    return differences != 0;
}
