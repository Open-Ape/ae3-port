// usage: replay_session <recording> : a session that was recorded with PS2X_IOP_RECORD, through the services.
//
// First the recording is repeated on the original modules, which gives all that went in and came out with its time. Then the
// services get the same input at the same times. The disc is what the original read from it, the card is made of the pages that
// it read, and the pads are what it was told.
//
// The two are not equally fast. So the order between services is not compared, and FILE3 may cut a read into other pieces.
// Compared are:
// - the answer to each call of an RPC service, and the start result of each module;
// - for each request to FILE3 its result and what lies at its target when FILE3 says that it is finished;
// - all other data for the main memory, that is, reports of pads and data of cards: for each address the same contents in the
//   same order;
// - the memory card at the end: each file with its contents, size, attributes and times.
// Pads and cards hang on the same serial bus, so the original asks the pads less often while a card is read. A pad report has a
// counter; ours with the same counter gets the same state of the pad.
// The sound driver runs on its own clock here, so the levels of the envelopes and the places of the streams in its answers are
// those of a slightly different moment. They are counted, but not as differences; sound/tests/compare compares them exactly.
#include "processor.h"

#include "iop_replay.h"
#include "recorded_card.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace {

using services::Bytes;
using services::View;
using services::word;

constexpr std::uint32_t set_register = 0x80000001, module_server = 0x80000006, sound_server = 0x11223344;
constexpr std::uint32_t ring_bytes = 29, ring_place = 30; // software registers of FILE3
constexpr std::size_t header_size = 16;                   // of a command
constexpr std::size_t report_size = 128, report_counter = 124; // of a pad

// ---- What one side says ----------------------------------------------------------------------------------------------

class Watcher {
public:
    explicit Watcher(std::function<Bytes(std::uint32_t, std::uint32_t)> second_memory) : second_(std::move(second_memory)) {}

    struct File {
        std::uint32_t number = 0;
        std::int64_t result = 0; // of a read: the bytes of all pieces
        Bytes data;
        std::uint32_t command = 0, ring_free = 0, status_target = 0; // of the message
        bool operator==(const File&) const = default;
    };
    using Name = std::pair<std::uint32_t, std::uint32_t>; // client and its id
    std::map<Name, std::vector<File>> files;
    std::map<std::pair<std::uint32_t, std::size_t>, std::vector<Bytes>> others; // by address and size
    std::uint32_t ring = 0, ring_size = 0;
    bool closed = false; // the recording is at its end, what comes now has no counterpart
    std::uint64_t unasked = 0; // answers that nobody waits for
    [[nodiscard]] bool waits(const Name& name) const { return open_.contains(name); }

    // A command of the main processor, with its header.
    void told(View command) {
        const std::uint32_t number = word(command, 8);
        if (number == set_register) {
            if (word(command, header_size) == ring_bytes) ring_size = word(command, header_size + 4);
            return;
        }
        // The size of the data stands above the size of the packet. The requests follow one another in the ring.
        const std::uint32_t size = word(command, 0) >> 8;
        if (!ring || !size) return;
        const Bytes data = second_(next(), size);
        for (std::uint32_t at = 0; at < size && word(data, at);) {
            const std::uint32_t kind = word(data, at + 4);
            Open& open = open_[{word(data, at + 8), word(data, at + 12)}];
            open = {};
            if (kind == read) {
                open = {word(data, at + 20), word(data, at + 24), (word(data, at + 28) & 1) != 0, 0};
            } else if (kind == load) {
                open = {word(data, at + 16), word(data, at + 24), (word(data, at + 28) >> 16 & 1) != 0, 0};
            } else if (kind == list) {
                open = {word(data, at + 16), word(data, at + 20) * (list_entry + 4) + word(data, at + 24), false, 0};
                names_[{word(data, at + 8), word(data, at + 12)}] = word(data, at + 24);
            }
            at += word(data, at);
        }
        place_ = (place_ + size) % ring_size;
    }
    [[nodiscard]] std::uint32_t next() const { return ring + place_; } // where the next requests lie

    // False if it is data of a file.
    bool copied(std::uint32_t address, View data) {
        address &= main_.size() - 1;
        if (address + data.size() > main_.size()) throw std::runtime_error("a copy behind the end of the main memory");
        std::ranges::copy(data, main_.begin() + address);
        // The last piece of a read is filled up to 16 bytes.
        for (const auto& [name, open] : open_)
            if (!open.in_second && address >= open.target && address < open.target + open.limit + 16) return false;
        if (!closed) others[{address, data.size()}].emplace_back(data.begin(), data.end());
        return true;
    }

    void said(std::uint32_t number, View packet) { // without the header
        if (number == set_register) {
            if (word(packet, 0) == ring_place) ring = word(packet, 4);
            return;
        }
        const Name name{word(packet, 8), word(packet, 12)};
        const auto found = open_.find(name);
        if (found == open_.end()) {
            if (!closed) ++unasked;
            return;
        }
        Open& open = found->second;
        const auto result = static_cast<std::int32_t>(word(packet, 16));
        const std::uint32_t kind = word(packet, 4);
        if (kind == read && result > 0) open.total += static_cast<std::uint32_t>(result);
        if (word(packet, 24) == 0) return;

        File file{kind, result, {}};
        if (kind == read && result >= 0) {
            file.result = open.total;
            file.data = open.in_second ? second_(open.target, open.total) : main(open.target, open.total);
        } else if (kind == list && result > 0) {
            file.data = main(open.target, static_cast<std::uint32_t>(result) * (list_entry + 4) + names_[name]);
        } else if (packet.size() > 32) { // the status of a file comes in the message itself
            file.data.assign(packet.begin() + 32, packet.end());
        }
        file.command = number;
        // The last piece of a read comes at another moment.
        if (kind != read && kind != load) file.ring_free = word(packet, 20) - ring;
        if (packet.size() > 32) file.status_target = word(packet, 28);
        files[name].push_back(std::move(file));
        open_.erase(found);
    }

private:
    static constexpr std::uint32_t read = 7, list = 10, load = 11, list_entry = 64;
    struct Open {
        std::uint32_t target = 0, limit = 0;
        bool in_second = false;
        std::uint32_t total = 0;
    };

    [[nodiscard]] Bytes main(std::uint32_t address, std::uint32_t size) const {
        address &= main_.size() - 1;
        if (address + std::size_t{size} > main_.size()) throw std::runtime_error("a target behind the end of the main memory");
        return {main_.begin() + address, main_.begin() + address + size};
    }

    std::function<Bytes(std::uint32_t, std::uint32_t)> second_;
    Bytes main_ = Bytes(std::size_t{32} << 20);
    std::uint32_t place_ = 0;
    std::map<Name, Open> open_;
    std::map<Name, std::uint32_t> names_;
};

// ---- The original ------------------------------------------------------------------------------------------------------

struct Write { std::uint32_t address; Bytes data; };
struct Allocate { std::uint32_t address, size; };
struct Free { std::uint32_t address; };
struct Load { std::uint32_t address; Bytes arguments; std::int32_t start; Bytes file; std::int32_t id = -1; }; // `file`: when it was loaded by name
struct MainRead { std::uint32_t address; Bytes data; }; // the second processor fetched something by itself
struct Call { std::uint32_t server, function, wanted; Bytes sent, answer; };
struct Command { Bytes packet; }; // with its header
struct PadState { std::uint32_t port; ps2x::iop::PadInputState state; };
struct Clock { ae3::DateTime time; }; // the original looked at the clock

struct Step {
    std::uint64_t cycle;
    std::variant<Write, Allocate, Free, Load, Call, Command, PadState, MainRead, Clock> what;
};

class Original final : public replay::Player {
public:
    using Player::Player;
    std::vector<Step> steps;
    std::map<std::uint32_t, Bytes> sectors;
    std::map<std::uint32_t, PadState> reported; // what a pad had said before the report with this counter
    RecordedCard::Pages cards[2], cards_at_end[2];
    std::uint64_t pages_written = 0;
    bool has_card[2]{};
    Watcher watcher{[this](std::uint32_t address, std::uint32_t size) {
        Bytes data(size);
        if (!iop().readMemory(address, data.data(), size)) throw std::runtime_error("no such memory in the original");
        return data;
    }};

private:
    template <typename What>
    void add(What what) { steps.push_back({iop().debugSnapshot().emulatorCycles, std::move(what)}); }

    void iop_written(std::uint32_t address, View data) override { add(Write{address, {data.begin(), data.end()}}); }
    void allocated(std::uint32_t address, std::uint32_t size) override { add(Allocate{address, size}); }
    void freed(std::uint32_t address) override { add(Free{address}); }
    void before_iop_load(std::uint32_t address, const Bytes& arguments) override { add(Load{address, arguments, -1, {}, -1}); }
    void before_load(const std::string& path, const Bytes& arguments) override {
        if (path.empty()) return;
        add(Load{0, arguments, -1, {}, -1});
        named_ = steps.size() - 1;
    }
    void file_read(View data) override {
        if (!named_) return;
        Bytes& file = std::get<Load>(steps[*named_].what).file;
        file.insert(file.end(), data.begin(), data.end());
    }
    void after_load(const std::string&, const ps2x::iop::ModuleLoadResult& result) override {
        named_.reset();
        for (auto step = steps.rbegin(); step != steps.rend(); ++step)
            if (auto* load = std::get_if<Load>(&step->what)) {
                load->start = result.startResult;
                load->id = result.moduleId;
                return;
            }
    }
    void before_rpc(const ps2x::iop::RpcRequest& r, bool from_iop, std::uint32_t source) override {
        Call call{r.sid, r.function, r.receive.size, {}, {}};
        if (from_iop) {
            call.sent.resize(r.send.size);
            (void)iop().readMemory(source, call.sent.data(), call.sent.size());
        }
        request_ = r;
        call_ = steps.size();
        add(std::move(call));
    }
    void after_rpc(const ps2x::iop::RpcRequest&) override { call_.reset(); }
    void guest_read(std::uint32_t address, View data) override {
        if (call_ && address == request_.send.address && data.size() == request_.send.size)
            std::get<Call>(steps[*call_].what).sent.assign(data.begin(), data.end());
        else add(MainRead{address, {data.begin(), data.end()}});
    }
    void guest_write(std::uint32_t address, View data) override {
        if (call_ && address == request_.receive.address && data.size() <= request_.receive.size)
            std::get<Call>(steps[*call_].what).answer.assign(data.begin(), data.end());
        else if (watcher.copied(address, data) && data.size() == report_size && last_pad_)
            reported.try_emplace(word(data, report_counter), *last_pad_);
    }
    void card_mounted(unsigned slot, bool present) override { has_card[slot & 1] = has_card[slot & 1] || present; }
    void card_read(unsigned slot, std::uint32_t page, View data) override {
        cards_at_end[slot & 1][page].assign(data.begin(), data.end());
        if (!written_[slot & 1].contains(page)) cards[slot & 1].try_emplace(page, data.begin(), data.end()); // as it was at the start
    }
    void card_written(unsigned slot, std::uint32_t page, View data) override {
        ++pages_written;
        written_[slot & 1].insert(page);
        cards_at_end[slot & 1][page].assign(data.begin(), data.end());
    }
    void card_erased(unsigned slot, std::uint32_t first) override {
        for (std::uint32_t page = first; page < first + ps2x::iop::nand::pagesPerBlock; ++page) {
            written_[slot & 1].insert(page);
            cards_at_end[slot & 1][page].assign(ps2x::iop::nand::pageSize, 0xFF);
        }
    }
    void value_of_computer(std::string_view name, View data) override {
        if (name != "clock" || data.size() < 8) return;
        const auto number = [data](std::size_t at) { return data[at] / 16 * 10 + data[at] % 16; };
        add(Clock{{2000 + number(7), number(6), number(5), number(3), number(2), number(1)}});
    }
    void command_in(View packet) override {
        const std::uint32_t place = word(packet, 4);
        if (place && word(packet, 0) >> 8 && watcher.ring && place != watcher.next()) throw std::runtime_error("requests at another place in the ring");
        watcher.told(packet);
        add(Command{{packet.begin(), packet.end()}});
    }
    void command_out(std::uint32_t number, View packet) override { watcher.said(number, packet.subspan(header_size)); }
    void disc_read(std::uint32_t first, View data) override {
        for (std::size_t i = 0; (i + 1) * services::sector_size <= data.size(); ++i) {
            const View sector = data.subspan(i * services::sector_size, services::sector_size);
            sectors[first + static_cast<std::uint32_t>(i)].assign(sector.begin(), sector.end());
        }
    }
    void pad_read(std::uint32_t port, const ps2x::iop::PadInputState& state) override {
        add(PadState{port, state});
        last_pad_ = PadState{port, state};
    }

    std::set<std::uint32_t> written_[2]; // pages of the cards
    std::optional<PadState> last_pad_;
    ps2x::iop::RpcRequest request_;
    std::optional<std::size_t> call_, named_; // the steps of the call and of the load by name that are going on
};

// ---- The world of the recording for the services -----------------------------------------------------------------------

class Recorded final : public ae3::Outside {
public:
    explicit Recorded(const Original& original) : original_(original) {
        std::random_device random;
        folder_ = std::filesystem::temp_directory_path() / ("replay_session_" + std::to_string(random()) + '_' + std::to_string(random()));
        for (unsigned slot = 0; slot < 2; ++slot) {
            if (!original.has_card[slot]) continue;
            cards_[slot] = folder_ / std::to_string(slot);
            RecordedCard card(original.cards[slot]);
            const bool formatted = card.write_to(cards_[slot]);
            std::printf("  card %u: %s, %u files, %u of them with all their contents\n", slot, formatted ? "formatted" : "no head", card.files, card.known_files);
        }
    }
    ~Recorded() override {
        std::error_code error;
        std::filesystem::remove_all(folder_, error);
    }
    std::size_t step = 0; // where the recording is
    std::function<std::uint64_t()> clock;
    std::uint32_t next_report = 0; // 0: none yet
    std::uint64_t unknown_sectors = 0;

    void set_pad(const PadState& p) {
        ae3::Pad& pad = pads_[p.port & 1];
        pad.connected = p.state.connected;
        pad.buttons = p.state.buttons;
        pad.sticks[0] = p.state.rightX; pad.sticks[1] = p.state.rightY;
        pad.sticks[2] = p.state.leftX; pad.sticks[3] = p.state.leftY;
        std::ranges::copy(p.state.pressure, pad.pressure);
    }

    std::uint32_t disc_sectors() override { return 0x200000; }
    bool read_disc(std::uint32_t first, std::uint32_t count, std::uint8_t* to) override {
        for (std::uint32_t i = 0; i < count; ++i, to += services::sector_size) {
            const auto sector = original_.sectors.find(first + i);
            if (sector != original_.sectors.end()) {
                std::ranges::copy(sector->second, to);
                continue;
            }
            ++unknown_sectors; // read ahead where the original did not
            std::fill_n(to, services::sector_size, std::uint8_t{0});
        }
        return true;
    }
    ae3::Pad pad(unsigned port) override {
        if (const auto state = original_.reported.find(next_report); next_report && state != original_.reported.end() && state->second.port == port) {
            set_pad(state->second);
            return pads_[port & 1];
        }
        // Without a report yet: both ask in each picture, the original a little later. So ours has to get what the original was
        // told next.
        constexpr std::uint64_t later = 40'000;
        for (std::size_t i = step; i < original_.steps.size() && original_.steps[i].cycle < clock() + later; ++i) {
            const auto* state = std::get_if<PadState>(&original_.steps[i].what);
            if (!state || state->port != port || original_.steps[i].cycle < clock()) continue;
            set_pad(*state);
            break;
        }
        return pads_[port & 1];
    }
    void rumble(unsigned, bool, std::uint8_t) override {}
    // What the original read for a call follows the call, too.
    ae3::DateTime now() override {
        for (std::size_t i = step; i < original_.steps.size(); ++i)
            if (const auto* read = std::get_if<Clock>(&original_.steps[i].what)) return time_ = read->time;
        return time_;
    }
    std::string card_folder(unsigned slot) override { return cards_[slot & 1].string(); }
    // What the original fetched for a call follows the call in the recording.
    bool read_main(std::uint32_t address, std::span<std::uint8_t> to) override {
        for (std::size_t i = step; i < original_.steps.size(); ++i) {
            const auto* read = std::get_if<MainRead>(&original_.steps[i].what);
            if (!read || address < read->address || address - read->address + to.size() > read->data.size()) continue;
            std::ranges::copy(View(read->data).subspan(address - read->address, to.size()), to.begin());
            return true;
        }
        return false;
    }

    // The cards as they are now against those that the original left.
    std::uint64_t compare_cards() const {
        std::uint64_t different = 0;
        for (unsigned slot = 0; slot < 2; ++slot) {
            if (!original_.has_card[slot]) continue;
            const std::filesystem::path theirs = folder_ / ("original " + std::to_string(slot));
            RecordedCard card(original_.cards_at_end[slot]);
            if (!card.write_to(theirs)) continue;
            const auto lines = index_of(theirs), own = index_of(cards_[slot]);
            std::uint64_t here = 0;
            for (const auto& [path, line] : lines) {
                const auto found = own.find(path);
                const bool same = found != own.end() && found->second == line && contents(theirs / relative(path)) == contents(cards_[slot] / relative(path));
                here += !same;
                if (!same) std::printf("  DIFFERENT on the card: %s: %s, ours %s\n", path.c_str(), line.c_str(), found == own.end() ? "is missing" : found->second.c_str());
            }
            for (const auto& [path, line] : own)
                if (!lines.contains(path)) {
                    ++here;
                    std::printf("  only on our card: %s: %s\n", path.c_str(), line.c_str());
                }
            std::printf("  card %u at the end: %zu files and directories, %u files with all their contents, %llu different; the original wrote %llu pages\n", slot,
                        lines.size(), card.known_files, static_cast<unsigned long long>(here), static_cast<unsigned long long>(original_.pages_written));
            different += here;
        }
        return different;
    }

private:
    static std::map<std::string, std::string> index_of(const std::filesystem::path& folder) {
        std::ifstream file(folder / services::CardFolder::index_name, std::ios::binary);
        std::map<std::string, std::string> lines;
        std::string path, line;
        std::getline(file, line); // title
        std::getline(file, line); // "formatted"
        while (std::getline(file, path) && std::getline(file, line)) lines[path] = line;
        return lines;
    }
    // The entry of the card itself is called "/".
    static std::string relative(const std::string& path) { return path == "/" ? "." : path; }
    static std::string contents(const std::filesystem::path& path) {
        if (!std::filesystem::is_regular_file(path)) return {};
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }

    const Original& original_;
    ae3::Pad pads_[2];
    ae3::DateTime time_{2006, 1, 1, 0, 0, 0};
    std::filesystem::path folder_, cards_[2];
};

// ---- The services --------------------------------------------------------------------------------------------------------

struct Score { std::uint64_t compared = 0, different = 0; };

class Session {
public:
    explicit Session(const Original& original) : original_(original), outside_(original), processor_(outside_, at_once()) {
        outside_.clock = [this] { return processor_.board().now(); };
    }

    bool play() {
        for (const Step& step : original_.steps) {
            outside_.step = static_cast<std::size_t>(&step - original_.steps.data());
            try {
                run_to(step.cycle);
                std::visit([this](const auto& what) { happen(what); }, step.what);
                collect();
            } catch (const std::exception& e) {
                if (stops_.insert(e.what()).second) std::printf("  STOPPED at cycle %llu: %s\n", static_cast<unsigned long long>(step.cycle), e.what());
                if (stops_.size() > 20) throw;
            }
        }
        watcher_.closed = true;
        run_to(processor_.board().now() + services::second * 5);
        return report();
    }

private:
    // The recording goes on when the original was ready, so be there before.
    static services::Timing at_once() {
        services::Timing timing;
        timing.like_the_console = false;
        return timing;
    }

    // One thing after the other, because what a message tells of must still lie in memory when it is looked at.
    void run_to(std::uint64_t cycle) {
        collect();
        while (processor_.next_event() <= cycle) {
            processor_.run_to(processor_.next_event());
            collect();
        }
        processor_.run_to(cycle);
        collect();
    }

    [[nodiscard]] std::uint32_t our_place(std::uint32_t address) const {
        const Watcher& theirs = original_.watcher;
        const bool in_ring = theirs.ring && address >= theirs.ring && address - theirs.ring < theirs.ring_size;
        return in_ring ? address - theirs.ring + watcher_.ring : address;
    }

    void happen(const Write& w) {
        std::ranges::copy(w.data, processor_.board().memory(our_place(w.address), static_cast<std::uint32_t>(w.data.size())).begin());
    }
    // The game uses the addresses that the original gave. ps2xIOP cuts memory finer than the console does, so two of its blocks
    // can lie in one unit of ours.
    void happen(const Allocate& a) {
        constexpr std::uint32_t unit = services::Heap::unit;
        if (!a.address) return;
        blocks_[a.address] = a.size;
        for (std::uint32_t at = a.address / unit; at <= (a.address + a.size - 1) / unit; ++at)
            if (units_[at]++ == 0 && processor_.board().heap().allocate(services::Heap::Place::at_address, unit, at * unit) != at * unit)
                throw std::runtime_error("the place that the original gave is not free");
    }
    void happen(const Free& f) {
        constexpr std::uint32_t unit = services::Heap::unit;
        const auto block = blocks_.find(f.address);
        if (block == blocks_.end()) return;
        for (std::uint32_t at = f.address / unit; at <= (f.address + block->second - 1) / unit; ++at)
            if (--units_[at] == 0) (void)processor_.board().heap().release(at * unit);
        blocks_.erase(block);
    }
    void happen(const Load& load) {
        Bytes request(260 + 252);
        std::uint32_t address = load.address;
        if (!load.file.empty()) {
            const auto size = static_cast<std::uint32_t>(load.file.size());
            address = processor_.board().heap().allocate(services::Heap::Place::highest, size, 0);
            std::ranges::copy(load.file, processor_.board().memory(address, size).begin());
        }
        services::put(request, 0, address);
        services::put(request, 4, static_cast<std::uint32_t>(load.arguments.size()));
        std::copy_n(load.arguments.begin(), std::min<std::size_t>(load.arguments.size(), 252), request.begin() + 260);
        processor_.call(module_server, 6, request, 8);
        if (!load.file.empty()) (void)processor_.board().heap().release(address);
        bool same = false;
        for (const auto& event : processor_.take_events())
            if (event.kind == Event::Kind::answer)
                same = word(event.data, 4) == static_cast<std::uint32_t>(load.start) &&
                       (static_cast<std::int32_t>(word(event.data, 0)) < 0) == (load.id < 0);
        ++loads_.compared;
        loads_.different += !same;
    }
    void happen(const Call& call) { open_calls_[processor_.call(call.server, call.function, call.sent, call.wanted)] = &call; }
    void happen(const Command& command) {
        const std::uint32_t size = word(command.packet, 0) >> 8, place = watcher_.next();
        watcher_.told(command.packet);
        processor_.command_with_data(word(command.packet, 8), View(command.packet).subspan(header_size), size ? place : 0, size);
    }
    void happen(const PadState& pad) { outside_.set_pad(pad); }
    void happen(const MainRead&) {}
    void happen(const Clock&) {}

    void collect() {
        for (const auto& event : processor_.take_events()) {
            if (event.kind == Event::Kind::copy) {
                const bool other = watcher_.copied(event.address, event.data);
                if (other && event.data.size() == report_size && word(event.data, report_counter))
                    outside_.next_report = word(event.data, report_counter) + 1;
            }
            else if (event.kind == Event::Kind::command) watcher_.said(event.number, event.data);
            else if (const auto call = open_calls_.find(event.number); call != open_calls_.end()) {
                compare_answer(event, *call->second);
                open_calls_.erase(call);
            }
        }
    }

    void compare_answer(const ae3::SecondProcessor::Event& event, const Call& call) {
        Score& score = answers_[{call.server, call.function}];
        ++score.compared;
        if (call.server == sound_server && event.data.size() == call.answer.size()) return compare_sound(event.data, call.answer, score);
        if (event.data == call.answer) return;
        ++score.different;
        if (printed_++ >= 40) return;
        const std::size_t both = std::min(event.data.size(), call.answer.size());
        std::size_t at = 0;
        while (at < both && event.data[at] == call.answer[at]) ++at;
        std::printf("  DIFFERENT answer of %x function %x at cycle %llu: from byte %zu on, ours %08x, original %08x (%zu and %zu bytes)\n",
                    call.server, call.function, static_cast<unsigned long long>(event.cycle), at, word(event.data, at & ~std::size_t{3}),
                    word(call.answer, at & ~std::size_t{3}), event.data.size(), call.answer.size());
    }

    // 48 envelopes, 48 places of streams, then states. What lies behind them the original never writes.
    void compare_sound(View ours, View theirs, Score& score) {
        constexpr std::size_t envelopes = 0xC0, places = 0x180, states = 0x190;
        bool different = false;
        for (std::size_t i = 0; i < std::min(states, ours.size()); i += 4) {
            Score& words = i < envelopes ? envelopes_ : i < places ? places_ : states_;
            ++words.compared;
            if (word(ours, i) == word(theirs, i)) continue;
            ++words.different;
            different = different || i >= places;
        }
        score.different += different;
    }

    bool report() {
        const auto number = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
        std::uint64_t different = stops_.size() + open_calls_.size() + loads_.different;
        for (const auto& [name, score] : answers_) {
            std::printf("  service %x function %x: %llu answers, %llu different\n", name.first, name.second, number(score.compared), number(score.different));
            different += score.different;
        }
        if (states_.compared)
            std::printf("  sound, words of the answers: %llu states, %llu different; at another moment: %llu of %llu envelopes, %llu of %llu places\n",
                        number(states_.compared), number(states_.different), number(envelopes_.different), number(envelopes_.compared),
                        number(places_.different), number(places_.compared));
        std::printf("  module loads: %llu, %llu different; calls never answered: %zu; sectors the original did not read: %llu\n",
                    number(loads_.compared), number(loads_.different), open_calls_.size(), number(outside_.unknown_sectors));
        different += compare_files() + compare_others() + outside_.compare_cards();
        std::printf("  DIFFERENCES: %llu\n", number(different));
        return different == 0;
    }

    std::uint64_t compare_files() {
        std::map<std::uint32_t, Score> kinds;
        std::uint64_t bytes = 0, different = 0;
        for (const auto& [name, list] : original_.watcher.files) {
            const auto& own = watcher_.files[name];
            for (std::size_t i = 0; i < list.size(); ++i) {
                Score& kind = kinds[list[i].number];
                ++kind.compared;
                bytes += list[i].data.size();
                if (i < own.size() && own[i] == list[i]) continue;
                ++kind.different;
                if (++different > 20) continue;
                std::printf("  DIFFERENT file request %x/%u: number %u result %lld with %zu bytes, ours ", name.first, name.second, list[i].number,
                            static_cast<long long>(list[i].result), list[i].data.size());
                if (i >= own.size()) std::puts("is missing");
                else std::printf("number %u result %lld with %zu bytes, first different at %td\n", own[i].number, static_cast<long long>(own[i].result), own[i].data.size(),
                                 std::ranges::mismatch(own[i].data, list[i].data).in1 - own[i].data.begin());
            }
        }
        for (const auto& [name, own] : watcher_.files) {
            const auto theirs = original_.watcher.files.find(name);
            const std::size_t count = theirs == original_.watcher.files.end() ? 0 : theirs->second.size();
            if (own.size() <= count) continue;
            // The end of the recording may have cut off one answer of the original.
            const bool cut_off = original_.watcher.waits(name);
            std::printf("  file request %x/%u: %zu answers only from ours%s\n", name.first, name.second, own.size() - count,
                        cut_off ? ", the original was still at it" : "");
            different += own.size() - count - cut_off;
        }
        if (watcher_.unasked != original_.watcher.unasked) {
            std::printf("  answers to no open request: %llu, ours %llu\n", static_cast<unsigned long long>(original_.watcher.unasked),
                        static_cast<unsigned long long>(watcher_.unasked));
            ++different;
        }
        for (const auto& [kind, score] : kinds)
            std::printf("  file requests with number %u: %llu, %llu different\n", kind, static_cast<unsigned long long>(score.compared), static_cast<unsigned long long>(score.different));
        std::printf("  data of file requests: %llu bytes\n", static_cast<unsigned long long>(bytes));
        return different;
    }

    // The table of the pads' sockets is as large as a report. It has the kind of the first device where a report has nothing.
    static bool is_table(View copy) { return copy.size() == report_size && word(copy, 76) != 0; }

    // The original sends some bytes that it never wrote: addresses of its own and what earlier calls left behind. Here they are
    // zero. In the table of the pads' sockets, and in the card service's block of 192 bytes: with an information it has three
    // words, with a read the sizes of the two ends, their places and as many bytes as the sizes say.
    static bool only_leftovers(View ours, View theirs) {
        const bool pads = is_table(theirs);
        for (std::size_t i = 0; i < ours.size(); ++i) {
            if (ours[i] == theirs[i]) continue;
            const bool table = pads && ((i >= 84 && i < 88) || (i >= 97 && i < 112) || i >= 124);
            const bool ends = word(ours, 0) <= 64 && word(ours, 4) <= 64;
            const bool card = ours.size() == 192 && (ends ? (i >= 16 + word(ours, 0) && i < 80) || i >= 80 + word(ours, 4)
                                                          : i >= 8 && (i < 144 || i >= 148));
            if (ours[i] != 0 || !(table || card)) return false;
        }
        return true;
    }

    std::uint64_t compare_others() {
        std::uint64_t different = 0, copies = 0, bytes = 0, leftovers = 0, more = 0;
        for (const auto& [place, list] : original_.watcher.others) {
            const auto& own = watcher_.others[place];
            std::uint64_t here = 0;
            std::size_t first = std::min(own.size(), list.size());
            for (std::size_t i = std::min(own.size(), list.size()); i-- > 0;)
                if (own[i] != list[i]) {
                    if (only_leftovers(own[i], list[i])) {
                        ++leftovers;
                        continue;
                    }
                    ++here;
                    first = i;
                }
            copies += list.size();
            bytes += list.size() * place.second;
            // More reports of pads are no difference, see above.
            const bool reports = place.second == report_size && own.size() > list.size() && std::ranges::none_of(list, [](const Bytes& copy) { return is_table(copy); });
            if (reports) more += own.size() - list.size();
            else different += std::max(own.size(), list.size()) - std::min(own.size(), list.size());
            if (here || own.size() != list.size()) std::printf("  copies to %x with %zu bytes: %zu, ours %zu, %llu different", place.first, place.second, list.size(), own.size(), static_cast<unsigned long long>(here));
            if (here) std::printf(" (first: number %zu, byte %td)", first, std::ranges::mismatch(own[first], list[first]).in1 - own[first].begin());
            if (here || own.size() != list.size()) std::puts("");
            different += here;
        }
        for (const auto& [place, own] : watcher_.others)
            if (!original_.watcher.others.contains(place)) {
                std::printf("  copies to %x with %zu bytes: only ours, %zu\n", place.first, place.second, own.size());
                different += own.size();
            }
        std::printf("  other copies (pads, cards): %llu with %llu bytes to %zu places, %llu different; %llu with leftovers of the original, %llu pad reports more\n",
                    static_cast<unsigned long long>(copies), static_cast<unsigned long long>(bytes), original_.watcher.others.size(),
                    static_cast<unsigned long long>(different), static_cast<unsigned long long>(leftovers), static_cast<unsigned long long>(more));
        return different;
    }

    using Event = ae3::SecondProcessor::Event;
    const Original& original_;
    Recorded outside_;
    services::Processor processor_;
    Watcher watcher_{[this](std::uint32_t address, std::uint32_t size) {
        const auto data = processor_.board().memory(address, size);
        return Bytes(data.begin(), data.end());
    }};
    std::map<std::uint32_t, const Call*> open_calls_;
    std::map<std::uint32_t, std::uint32_t> blocks_; // of the original, address and size
    std::map<std::uint32_t, unsigned> units_;       // how many of them lie in a unit of our memory
    std::map<std::pair<std::uint32_t, std::uint32_t>, Score> answers_;
    Score loads_, envelopes_, places_, states_;
    std::set<std::string> stops_;
    int printed_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: replay_session <recording>\n");
        return 2;
    }
    try {
        replay::Tape tape(argv[1]);
        Original original(tape);
        const bool whole = original.play();
        std::printf("%s: %s, %zu steps, %zu sectors of the disc\n", argv[1], whole ? "whole" : "cut off", original.steps.size(), original.sectors.size());
        return Session(original).play() ? 0 : 1;
    } catch (const std::exception& e) {
        std::printf("STOPPED: %s\n", e.what());
        return 1;
    }
}
