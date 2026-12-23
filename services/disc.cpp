#include "disc.h"

#include "timing.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace services {
namespace {

constexpr std::uint32_t module_version = 0x226;    // CDVDFSV and CDVDMAN of IOPRP300 say the same
constexpr std::uint32_t playstation2_dvd = 0x14;   // sceCdGetDiskType
constexpr std::uint32_t ready = 2, not_ready = 6;  // sceCdDiskReady
constexpr std::uint32_t block_sectors = Drive::block_sectors;
constexpr std::uint32_t part_sectors = 64;         // CDVDFSV and CDVDMAN order no more than this at once
constexpr std::uint32_t line = 64;                 // cache line of the main processor
constexpr int read_attempts = 6;
constexpr std::uint32_t dummy_reads = 3;           // between two attempts

// How often the original looks again.
constexpr std::uint64_t start_poll = 10 * millisecond, ready_poll = 2 * millisecond, position_poll = 8 * millisecond;

enum ControlFunction : std::uint32_t {
    get_clock = 0x01,
    get_disc_type = 0x03,
    get_error = 0x04,
    set_media = 0x22,
    set_priority = 0x23,
    set_time_limit = 0x25
};
enum DriveFunction : std::uint32_t {
    read_main = 1,
    seek = 5,
    standby = 6,
    stop = 7,
    pause = 8,
    read_second = 13,
    get_ready = 14
};

// What the main processor sends for both kinds of read.
struct ReadRequest {
    static constexpr std::size_t sector = 0, count = 4, destination = 8, retries = 12, edges = 16, progress = 20;
};
// ... and gets back in the 144 bytes for its read interrupt.
struct Edges {
    static constexpr std::size_t head_size = 0, tail_size = 4, head_address = 8, tail_address = 12;
    static constexpr std::size_t head = 16, tail = 80;
};

[[noreturn]] void unfinished(const std::string& what) { throw std::runtime_error("disc: " + what + " is not there"); }

[[nodiscard]] std::uint8_t bcd(int value) { return static_cast<std::uint8_t>(value / 10 * 16 + value % 10); }

void copy_text(std::span<std::uint8_t> to, std::size_t offset, View from) {
    if (offset + from.size() >= to.size()) unfinished("a name that runs out of the catalog");
    std::ranges::copy(from, to.begin() + static_cast<std::ptrdiff_t>(offset));
    to[offset + from.size()] = 0;
}

[[nodiscard]] std::string_view name_at(View data, std::size_t offset) {
    const auto rest = data.subspan(offset);
    const auto end = std::ranges::find(rest, std::uint8_t{0});
    return {reinterpret_cast<const char*>(rest.data()), static_cast<std::size_t>(end - rest.begin())};
}

} // namespace

// ---- Catalog

bool DiscCatalog::is_volume(View sector) {
    return sector.size() == sector_size && name_at(sector, 1).substr(0, 5) == "CD001";
}

// ISO 9660, path table: length of the name, sector, number of the directory above, name. Only its first sector is read.
void DiscCatalog::set_directories(View sector) {
    std::size_t at = 0, index = 0;
    while (index < directory_limit && at < sector.size() && sector[at] != 0) {
        const std::size_t entry = index * directory_size, length = sector[at];
        put(std::span(directories_), entry, static_cast<std::uint32_t>(index + 1));
        put(std::span(directories_), entry + 4, std::uint32_t{get<std::uint8_t>(sector, at + 6)});
        put(std::span(directories_), entry + 8, word(sector, at + 2));
        Bytes name(length);
        for (std::size_t i = 0; i < length; ++i) name[i] = get<std::uint8_t>(sector, at + 8 + i);
        copy_text(directories_, entry + 12, name);
        at += 8 + length + (length & 1);
        ++index;
    }
    if (index < directory_limit) put(std::span(directories_), index * directory_size + 4, std::uint32_t{0});
    has_volume_ = true;
    current_ = 0;
}

// ISO 9660, directory: again only its first sector, and at most 64 files.
void DiscCatalog::set_files(int directory, View sector) {
    enum Record : std::size_t { place = 2, size = 10, year = 18, month, day, hour, minute, second, flags = 25,
                                name_length = 32, name = 33 };
    const std::span files(files_);
    std::size_t at = 0, index = 0;
    while (index < file_limit && at < sector.size() && sector[at] != 0) {
        const std::size_t entry = index * entry_size;
        const auto byte = [&](std::size_t offset) { return get<std::uint8_t>(sector, at + offset); };
        put(files, entry, word(sector, at + place));
        put(files, entry + 4, word(sector, at + size));
        put(files, entry + 30, static_cast<std::uint16_t>(byte(year) + 1900));
        put(files, entry + 29, byte(month));
        put(files, entry + 28, byte(day));
        put(files, entry + 27, byte(hour));
        put(files, entry + 26, byte(minute));
        put(files, entry + 25, byte(second)); // the byte before it is never written
        put(files, entry + 32, std::uint32_t{byte(flags)});
        // The first two are the directory itself and the one above it. On the disc they have no names.
        Bytes text(index == 0 ? 1 : index == 1 ? 2 : byte(name_length), std::uint8_t{'.'});
        for (std::size_t i = 0; index > 1 && i < text.size(); ++i) text[i] = byte(name + i);
        copy_text(files, entry + 8, text);
        at += byte(0);
        ++index;
    }
    if (index < file_limit) files_[index * entry_size + 8] = 0;
    current_ = directory;
}

int DiscCatalog::child(int parent, const std::string& name) const {
    for (std::size_t index = 0; index < directory_limit; ++index) {
        const std::size_t entry = index * directory_size;
        const std::uint32_t above = word(directories_, entry + 4);
        if (above == 0) break;
        if (above == static_cast<std::uint32_t>(parent) && name_at(directories_, entry + 12) == name)
            return static_cast<int>(index) + 1;
    }
    return no_directory;
}

DiscCatalog::Place DiscCatalog::locate(const std::string& path) const {
    constexpr std::size_t level_limit = 8, part_limit = 32;
    if (path.empty() || path[0] != '\\') return {};
    Place place{1, {}};
    std::string last; // stays for a path that ends with a stroke
    std::size_t at = 0;
    for (std::size_t level = 0; level < level_limit; ++level) {
        const std::size_t end = std::min(path.find('\\', at), path.size());
        const std::string part = path.substr(at, end - at);
        if (part.size() >= part_limit) unfinished("a path with a part of 32 letters or more");
        if (end == path.size()) {
            if (part.empty() && last.empty()) return {};
            place.name = part;
            return place;
        }
        place.directory = child(place.directory, part);
        if (place.directory == no_directory) return {};
        last = part;
        at = end + 1;
    }
    return {}; // too deep
}

std::uint32_t DiscCatalog::sector_of(int directory) const {
    return word(directories_, (static_cast<std::size_t>(directory) - 1) * directory_size + 8);
}

// Only the first twelve letters count: a name of eight and three with its dot.
View DiscCatalog::find(const std::string& name) const {
    constexpr std::size_t letters = 12;
    for (std::size_t index = 0; index < file_limit; ++index) {
        const std::string_view entry = name_at(files_, index * entry_size + 8);
        if (entry.empty()) break;
        if (entry.substr(0, letters) == std::string_view(name).substr(0, letters))
            return View(files_).subspan(index * entry_size, entry_size);
    }
    return {};
}

// ---- Calls

Disc::Disc(Board& board, Drive& drive) : board_(board), drive_(drive) {}

std::vector<std::uint32_t> Disc::servers() const {
    return {start_server, control_server, drive_server, search_server, ready_server_old, ready_server};
}

Disc::Thread& Disc::thread_of(std::uint32_t server) {
    switch (server) {
    case drive_server: case search_server: return drive_thread_;
    case ready_server: return ready_thread_;
    default: return control_thread_;
    }
}

Disc::Desk& Disc::desk_of(std::uint32_t server) {
    switch (server) {
    case start_server: return start_desk_;
    case control_server: return control_desk_;
    case drive_server: return drive_desk_;
    case search_server: return search_desk_;
    default: return ready_desk_;
    }
}

void Disc::call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size,
                std::uint32_t number) {
    const auto known = servers();
    if (std::ranges::find(known, server) == known.end()) unknown(server, function);
    Desk& desk = desk_of(server);
    if (sent.size() > desk.request.size()) unfinished("a call with more data than CDVDFSV has room for");
    Thread& thread = thread_of(server);
    thread.calls.push_back({server, function, Bytes(sent.begin(), sent.end()), answer_size, number, &desk});
    work(thread);
}

void Disc::work(Thread& thread) {
    while (!thread.working && !thread.calls.empty()) {
        const Call call = std::move(thread.calls.front());
        thread.calls.pop_front();
        thread.working = true;
        std::ranges::copy(call.sent, call.desk->request.begin());
        run(call);
    }
}

void Disc::run(const Call& call) {
    switch (call.server) {
    case start_server: return start(call); // it does not look at the number of the function
    case control_server: return control(call);
    case drive_server: return move_drive(call);
    case search_server: return search(call);
    default: return wait_until_ready(call);
    }
}

void Disc::finish(const Call& call) {
    const Bytes& reply = call.desk->reply;
    board_.answer(call.number, Bytes(reply.begin(), reply.begin() + static_cast<std::ptrdiff_t>(
                                                       std::min<std::size_t>(call.answer_size, reply.size()))));
    Thread& thread = thread_of(call.server);
    thread.working = false;
    work(thread);
}

void Disc::send_word(std::uint32_t address, std::uint32_t value) { board_.copy(address, words({value})); }

// ---- Start, state, clock

void Disc::start(const Call& call) {
    enum Mode : std::uint32_t { wait_for_drive = 0, end = 5 };
    const std::uint32_t mode = word(call.desk->request, 0);
    if (drive_.busy()) unfinished("sceCdInit while the drive works");
    const auto done = [this, call, mode] {
        drive_.set_usable(mode != end);
        drive_.set_error(Drive::no_error);
        std::ranges::copy(words({1, module_version, module_version, 0}), call.desk->reply.begin());
        finish(call);
    };
    if (mode == wait_for_drive) board_.after(board_.timing().like_the_console ? start_poll : 1, done);
    else done();
}

void Disc::read_clock(Desk& desk) {
    const ae3::DateTime now = board_.outside().now();
    const std::uint8_t clock[8]{0, bcd(now.second), bcd(now.minute), bcd(now.hour),
                                0, bcd(now.day), bcd(now.month), bcd(now.year % 100)};
    put(std::span(desk.reply), 0, std::uint32_t{1});
    std::ranges::copy(clock, desk.reply.begin() + 4);
}

void Disc::control(const Call& call) {
    Desk& desk = *call.desk;
    const auto reply = [&desk](std::uint32_t value) { put(std::span(desk.reply), 0, value); };
    const std::uint32_t first = word(desk.request, 0);
    switch (call.function) {
    case get_clock: read_clock(desk); break;
    case get_disc_type: reply(playstation2_dvd); break;
    case get_error: reply(drive_.error()); break;
    case set_media:
        // With more than one word the byte behind the first must be zero, or nothing happens and the last answer goes
        // out again.
        if (call.sent.size() == 4 || desk.request[4] == 0) {
            drive_.set_media(first);
            reply(1);
        }
        break;
    case set_priority: // of CDVDFSV's threads, which are not modelled
        reply(first >= 9 && first <= 123 ? 0u : static_cast<std::uint32_t>(-403));
        break;
    case set_time_limit: // for commands that hang; none does here
        reply(!drive_.busy() && (first == 1 || first == 2) ? 1 : 0);
        break;
    default: unknown(call.server, call.function);
    }
    finish(call);
}

void Disc::wait_until_ready(const Call& call) {
    enum Mode : std::uint32_t { wait = 0, raw_state = 8 };
    const std::uint32_t mode = word(call.desk->request, 0);
    if (mode == raw_state) unfinished("sceCdDiskReady(8), the drive's own state byte");
    if (mode == wait && drive_.busy()) {
        const std::uint64_t poll = board_.timing().like_the_console ? ready_poll : 1;
        board_.after(poll, [this, call] { drive_.when_idle([this, call] { wait_until_ready(call); }); });
        return;
    }
    put(std::span(call.desk->reply), 0, drive_.busy() ? not_ready : ready);
    finish(call);
}

// ---- The drive

void Disc::move_drive(const Call& call) {
    const auto reply = [&call](std::uint32_t value) { put(std::span(call.desk->reply), 0, value); };
    const Timing& timing = board_.timing();
    const auto time = [&timing](std::uint64_t cycles) { return timing.like_the_console ? cycles : 1; };
    const auto done = [this, call] { finish(call); };
    switch (call.function) {
    case read_main: return read_to_main(call);
    case read_second: return read_to_second(call);
    case get_ready:
        reply(drive_.ready_to_read() ? ready : not_ready);
        return finish(call);
    case seek: case standby: case stop: case pause: break;
    default: unknown(call.server, call.function);
    }
    if (drive_.busy()) { // refused, but the answer waits for the end of what the drive does
        reply(0);
        return drive_.when_idle(done);
    }
    reply(1);
    const std::uint32_t head = drive_.head(), to = word(call.desk->request, 0);
    switch (call.function) {
    case seek: return drive_.move(time(timing.disc_read(head, to, 0)), to, done);
    // To start and to stop the disc takes about as long as the longest way of the head: there is no better number.
    case standby: return drive_.move(time(drive_.stopped() ? timing.longest_seek : timing.rotation_wait), head, done);
    case stop: return drive_.stop(time(timing.longest_seek), done);
    default: return drive_.move(time(timing.rotation_wait), head, done);
    }
}

// ---- Read into the main memory

// The main processor's cache works in lines of 64 bytes. CDVDFSV writes whole lines directly; what is left over at both
// ends goes into a buffer of its own, and the main processor's interrupt puts it in its place.
struct Disc::MainRead {
    Call call;
    std::uint32_t first, end;      // sectors
    std::uint32_t destination;
    std::uint32_t head, body, tail; // bytes
    std::uint32_t done = 0;        // bytes

    // The part that is being read: whole lines, at most 64 sectors of them.
    std::uint32_t sector = 0, count = 0, offset = 0, bytes = 0, target = 0;
    std::uint32_t arrived = 0; // sectors
    std::uint32_t sent = 0;    // bytes
    Bytes rest;                // read, not yet sent
    int attempt = 0;

    [[nodiscard]] std::uint32_t next_sector() const { return first + done / sector_size; }
};

void Disc::read_to_main(const Call& call) {
    const View request = call.desk->request;
    const std::uint32_t first = word(request, ReadRequest::sector), count = word(request, ReadRequest::count);
    const std::uint32_t destination = word(request, ReadRequest::destination), size = count * sector_size;
    if (count > 0xFFFFFFFF / sector_size) unfinished("a read of more than 4 GB");
    auto read = std::make_shared<MainRead>();
    read->call = call;
    read->first = first;
    read->end = first + count;
    read->destination = destination;
    read->head = (line - destination % line) % line;
    if (count == 0 && read->head != 0) unfinished("a read of no sectors to an address between two lines");
    read->tail = (destination + size) % line;
    read->body = size - read->head - read->tail;
    if (read->head == 0) return read_body(read);
    read_edge(read, Edges::head, read->head, [this, read](bool good) {
        if (good) return read_body(read);
        // Only here. After a later error the main processor is told to take both ends from the buffer, although the
        // second is still that of an earlier read.
        read->head = read->tail = 0;
        end_read(*read);
    });
}

// Two sectors although one would do, unless the request ends before.
void Disc::read_edge(const std::shared_ptr<MainRead>& read, std::size_t place, std::uint32_t size, Then then) {
    if (!drive_.ready_to_read()) {
        // The original waits for the end of whatever the drive does, although that is not its read.
        return drive_.when_idle([this, then = std::move(then)] {
            if (drive_.error() == Drive::no_error) drive_.set_error(Drive::read_failed); // an older error stays
            then(false);
        });
    }
    const std::uint32_t sector = read->next_sector();
    const std::uint32_t offset = read->done % sector_size;
    drive_.read({sector, sector + 2 > read->end ? 1u : 2u},
             [this, place, size, offset](std::uint32_t, View data) {
                 std::ranges::copy(data.subspan(offset, size), edges_.begin() + static_cast<std::ptrdiff_t>(place));
             },
             [read, size, then](bool good) {
                 if (good) read->done += size;
                 then(good);
             });
}

void Disc::read_body(const std::shared_ptr<MainRead>& read) {
    if (read->body == 0) return read_tail(read);
    read->target = read->destination + read->done;
    read->sector = read->next_sector();
    read->offset = read->done % sector_size;
    if (read->body > part_sectors * sector_size) {
        const std::uint32_t uneven = read->sector % block_sectors;
        read->count = uneven ? block_sectors - uneven : part_sectors;
        read->bytes = read->count * sector_size;
    } else {
        read->bytes = read->body;
        read->count = (read->bytes + sector_size - 1) / sector_size;
    }
    if (read->offset) ++read->count;
    read->count = std::min(read->count, read->end - read->sector);
    read->attempt = 0;
    progress_ = read->done;
    read_part(read);
}

void Disc::read_part(const std::shared_ptr<MainRead>& read) {
    read->arrived = read->sent = 0;
    read->rest.clear();
    if (!drive_.ready_to_read()) {
        drive_.set_error(Drive::read_failed);
        return end_read(*read);
    }
    drive_.read({read->sector, read->count},
             [this, read](std::uint32_t index, View data) { send_block(*read, index, data); },
             [this, read](bool good) {
                 if (!good) return try_again(read, dummy_reads);
                 send_word(word(read->call.desk->request, ReadRequest::progress), progress_);
                 read->done += read->bytes;
                 read->body -= read->bytes;
                 read_body(read);
             });
}

void Disc::send_block(MainRead& read, std::uint32_t index, View block) {
    const auto sectors = static_cast<std::uint32_t>(block.size() / sector_size);
    const bool last = index + sectors == read.count;
    if (read.offset == 0) {
        // One transfer with an entry for each sector.
        for (std::uint32_t i = 0; i < sectors; ++i)
            board_.copy(read.target + read.sent + i * sector_size,
                        block.subspan(std::size_t{i} * sector_size, sector_size));
        read.sent += sectors * sector_size;
    } else {
        const View data = index == 0 ? block.subspan(read.offset) : block;
        read.rest.insert(read.rest.end(), data.begin(), data.end());
        // The end of the last sector waits for the next block.
        const std::uint32_t size = last ? read.bytes - read.sent : (index == 0 ? sectors - 1 : sectors) * sector_size;
        board_.copy(read.target + read.sent, View(read.rest).first(size));
        read.rest.erase(read.rest.begin(), read.rest.begin() + static_cast<std::ptrdiff_t>(size));
        read.sent += size;
    }
    end_block(read, sectors);
}

// The original adds the block that comes next, not the one that has just gone out.
void Disc::end_block(MainRead& read, std::uint32_t sectors) {
    read.arrived += sectors;
    if (read.arrived == read.count) return;
    progress_ += std::min(block_sectors, read.count - read.arrived) * sector_size;
    send_word(word(read.call.desk->request, ReadRequest::progress), progress_);
}

// After an error the drive reads somewhere near, three times, and then the whole part once more.
void Disc::try_again(const std::shared_ptr<MainRead>& read, std::uint32_t dummy) {
    const std::uint8_t retries = read->call.desk->request[ReadRequest::retries];
    const bool forbidden = retries >= 1 && retries <= 4;
    if (forbidden || (dummy == dummy_reads && ++read->attempt == read_attempts)) {
        if (!forbidden) drive_.set_error(Drive::read_failed);
        // Without another attempt it goes through the other blocks all the same, only without data.
        while (forbidden && read->arrived < read->count)
            end_block(*read, std::min(block_sectors, read->count - read->arrived));
        return end_read(*read);
    }
    constexpr std::uint32_t near_start = 96;
    const std::uint32_t way = dummy * block_sectors;
    drive_.read({read->sector < near_start ? read->sector + near_start + way : read->sector - way, block_sectors},
             [](std::uint32_t, View) {}, [this, read, dummy](bool) {
                 if (dummy == 1) return read_part(read);
                 try_again(read, dummy - 1);
             });
}

void Disc::read_tail(const std::shared_ptr<MainRead>& read) {
    if (read->tail == 0) return end_read(*read);
    read_edge(read, Edges::tail, read->tail, [this, read](bool) { end_read(*read); });
}

void Disc::end_read(MainRead& read) {
    const View request = read.call.desk->request;
    const std::uint32_t size = (read.end - read.first) * sector_size;
    put(std::span(edges_), Edges::head_size, read.head);
    put(std::span(edges_), Edges::tail_size, read.tail);
    put(std::span(edges_), Edges::head_address, read.destination);
    put(std::span(edges_), Edges::tail_address, (read.destination + size) / line * line);
    board_.copy(word(request, ReadRequest::edges), edges_);
    progress_ = read.done;
    send_word(word(request, ReadRequest::progress), progress_);
    put(std::span(read.call.desk->reply), 0, read.done);
    finish(read.call);
}

// ---- Read into the second processor's memory

struct Disc::SecondRead {
    Call call;
    std::uint32_t before_last = 0; // sectors that had come before the latest block
    bool working = true;
};

void Disc::read_to_second(const Call& call) {
    const View request = call.desk->request;
    const std::uint32_t first = word(request, ReadRequest::sector), count = word(request, ReadRequest::count);
    const std::uint32_t destination = word(request, ReadRequest::destination);
    if (!drive_.ready_to_read()) return report_other_read(call);
    if (count > ae3::SecondProcessor::memory_size / sector_size)
        unfinished("a read of more than the second memory holds");
    (void)board_.memory(destination, count * sector_size); // now, not in the middle of the read
    auto read = std::make_shared<SecondRead>();
    read->call = call;
    // CDVDMAN cuts a long read into parts, the first of them up to the next multiple of 16.
    const std::uint32_t uneven = first % block_sectors;
    drive_.read({first, count, block_sectors, count > part_sectors && uneven ? block_sectors - uneven : block_sectors},
             [this, read, destination](std::uint32_t index, View data) {
                 std::ranges::copy(data, board_.memory(destination + index * sector_size,
                                                       static_cast<std::uint32_t>(data.size())).begin());
                 read->before_last = index;
             },
             [read](bool) { read->working = false; });
    report_position(read);
}

// The original's thread looks every eight milliseconds how far the drive is, and answers when it finds it idle.
void Disc::report_position(const std::shared_ptr<SecondRead>& read) {
    if (!read->working) return finish(read->call);
    progress_ = read->before_last * sector_size;
    send_word(word(read->call.desk->request, ReadRequest::progress), progress_);
    board_.after(board_.timing().like_the_console ? position_poll : 1, [this, read] { report_position(read); });
}

// A read that was refused. The original goes through the same loop, so while FILE3 reads it tells how far that read is,
// and answers when it finds the drive idle.
void Disc::report_other_read(const Call& call) {
    if (!drive_.busy()) {
        drive_.set_error(Drive::not_started);
        return finish(call);
    }
    progress_ = drive_.read_position();
    send_word(word(call.desk->request, ReadRequest::progress), progress_);
    board_.after(board_.timing().like_the_console ? position_poll : 1, [this, call] { report_other_read(call); });
}

// ---- Search

void Disc::search(const Call& call) {
    // Three sizes of request: with a layer, without, and an old one with a shorter entry.
    constexpr std::size_t with_layer = 300, without_layer = 296;
    const View request = call.desk->request;
    if (call.sent.size() == with_layer && word(request, 296) != 0) unfinished("the search on the second layer");
    const std::size_t name = call.sent.size() == with_layer || call.sent.size() == without_layer ? 36 : 32;
    const std::string path = text(request, name, request.size());

    const auto fail = [this, call] { end_search(call, 0, {}); };
    const auto in_directory = [this, call, path, fail] {
        const DiscCatalog::Place place = catalog_.locate(path);
        if (place.directory == DiscCatalog::no_directory) return fail();
        load_files(place.directory, [this, call, place, fail](bool good) {
            if (!good) return fail();
            const View entry = catalog_.find(place.name);
            end_search(call, entry.empty() ? 0 : 1, entry);
        });
    };
    if (catalog_.has_volume()) return in_directory();
    load_volume([in_directory, fail](bool good) {
        if (good) in_directory();
        else fail();
    });
}

// A search does not wait. While somebody else reads it finds nothing, and the error does not tell why.
bool Disc::may_search() {
    if (drive_.ready_to_read()) return true;
    if (!drive_.busy()) drive_.set_error(Drive::not_started);
    return false;
}

void Disc::load_volume(Then then) {
    const auto start = [this](std::uint32_t sector, std::shared_ptr<Bytes> data, Then next) {
        if (!may_search()) return next(false);
        drive_.read({sector, 1}, [data](std::uint32_t, View read) { data->assign(read.begin(), read.end()); },
                 std::move(next));
    };
    auto data = std::make_shared<Bytes>();
    start(DiscCatalog::volume_sector, data, [this, start, data, then](bool good) {
        if (!good || !DiscCatalog::is_volume(*data)) return then(false);
        start(DiscCatalog::directories_sector, data, [this, data, then](bool read) {
            if (read) catalog_.set_directories(*data);
            then(read);
        });
    });
}

void Disc::load_files(int directory, Then then) {
    if (catalog_.has_files_of(directory)) return then(true);
    if (!may_search()) {
        catalog_.forget_files();
        return then(false);
    }
    drive_.read({catalog_.sector_of(directory), 1},
             [this, directory](std::uint32_t, View data) { catalog_.set_files(directory, data); },
             [this, then](bool good) {
                 if (!good) catalog_.forget_files();
                 then(good);
             });
}

// The caller's own request goes back to it, with the entry in front if there is one, also when nothing was found.
void Disc::end_search(const Call& call, std::uint32_t result, View entry) {
    Bytes& request = call.desk->request;
    const std::size_t size = call.sent.size() == 300 || call.sent.size() == 296 ? 36 : 32;
    const std::uint32_t destination = word(request, size + 256);
    std::ranges::copy(entry, request.begin());
    board_.copy(destination, View(request).first(size));
    put(std::span(call.desk->reply), 0, result);
    finish(call);
}

} // namespace services
