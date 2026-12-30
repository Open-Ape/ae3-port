#include "cards.h"

#include "oddities.h" // common/
#include "timing.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace services {
namespace {

enum class Function : std::uint32_t {
    information = 0x01, open = 0x02, close = 0x03, seek = 0x04, read = 0x05, write = 0x06, flush = 0x0A,
    change_directory = 0x0C, list = 0x0D, set_information = 0x0E, remove = 0x0F, format = 0x10, unformat = 0x11,
    free_entries = 0x12, priority = 0x14, slots = 0x15, start = 0xFE
};

// The versions in the heads of the two modules. The library wants at least 0x20A and 0x20E.
constexpr std::uint32_t server_version = 0x0210, manager_version = 0x0230;

namespace open_flag {
constexpr std::uint32_t read = 0x0001, write = 0x0002, folder = 0x0040, create = 0x0200, special = 0x1800;
constexpr std::uint32_t makes = folder | create;
}

namespace set_flag {
constexpr std::uint32_t created = 0x01, modified = 0x02, mode = 0x04, attributes = 0x08, name = 0x10, mode_too = 0x0200;
}

// What the main processor may change of an entry's mode.
constexpr std::uint16_t changeable_mode = 0x180F;

constexpr std::size_t name_size = 32, entry_size = 64, edges_size = 192, path_size = 1024;
constexpr std::uint32_t system_area = 35 * 1024; // what formatting writes: the head, the two tables and the root

// Offsets of the fields that a call with a handle and one with a name have in common.
constexpr std::size_t by_handle_size = 12, by_handle_offset = 16, by_handle_origin = 20, by_handle_buffer = 24,
                      by_handle_parameter = 28;
constexpr std::size_t by_name_flags = 8, by_name_count = 12, by_name_table = 16;

[[noreturn]] void unfinished(const std::string& what) {
    throw std::runtime_error("memory card: " + what + " is not supported here");
}

bool has_wildcards(const std::string& name) {
    return std::ranges::any_of(name, [](char c) { return c == '?' || c == '*' || static_cast<unsigned char>(c) < 32; });
}

std::string last_part(const std::string& name) { return name.substr(name.rfind('/') + 1); } // npos + 1 is 0

bool is_dots(const std::string& name) { return name == "." || name == ".."; }

// '?' is any character, '*' any number of them. As in the original, a name that ends where a '?' stands fits, whatever
// comes behind it.
bool matches(std::string_view name, std::string_view pattern) {
    for (;;) {
        const std::size_t special = pattern.find_first_of("?*");
        if (special == std::string_view::npos) return name == pattern;
        if (name.substr(0, special) != pattern.substr(0, special)) return false;
        pattern.remove_prefix(special);
        name.remove_prefix(special);
        while (!pattern.empty() && pattern[0] == '?') {
            if (name.empty()) return true;
            pattern.remove_prefix(1);
            name.remove_prefix(1);
        }
        if (pattern.empty() || pattern[0] != '*') continue;
        const std::size_t next = pattern.find_first_not_of("?*");
        if (next == std::string_view::npos) return true;
        pattern.remove_prefix(next);
        for (;;) {
            const std::size_t start = name.find(pattern[0]);
            if (start == std::string_view::npos) return false;
            name.remove_prefix(start);
            if (matches(name, pattern)) return true;
            name.remove_prefix(1);
        }
    }
}

void put_time(std::span<std::uint8_t> to, std::size_t offset, const CardTime& time) {
    std::ranges::copy(time, to.begin() + static_cast<std::ptrdiff_t>(offset));
}

CardTime get_time(View from, std::size_t offset) { return get<CardTime>(from, offset); }

// The files of the computer are read or written as long as this is there, also if something in it fails.
class FilesInUse {
public:
    explicit FilesInUse(ae3::Outside& outside) : outside_(outside) { outside_.waits_for_files(true); }
    ~FilesInUse() { outside_.waits_for_files(false); }
    FilesInUse(const FilesInUse&) = delete;
    FilesInUse& operator=(const FilesInUse&) = delete;

private:
    ae3::Outside& outside_;
};

} // namespace

Cards::Cards(Board& board) : board_(board), packet_(1048), staging_(staging_size) {}

// --- The queue --------------------------------------------------

void Cards::call(std::uint32_t, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) {
    if (sent.size() > packet_.size()) unfinished("a packet of " + std::to_string(sent.size()) + " bytes");
    waiting_.push_back({function, Bytes(sent.begin(), sent.end()), answer_size, number});
    if (!busy_) {
        busy_ = true;
        board_.after(0, [this] { start(); });
    }
}

void Cards::start() {
    const Request& request = waiting_.front();
    std::ranges::copy(request.sent, packet_.begin());
    copies_.clear();
    bytes_moved_ = 0;
    try {
        answer_[0] = static_cast<std::uint32_t>(run(request.function));
    } catch (const std::runtime_error& problem) {
        // Something that the original does and this does not, or a refusal of the computer that nobody has thought of. The
        // game waits for an answer. It must not be the one of the call before: that may have said that all is well, and
        // the game would take a save for written that is not.
        ae3::odd(problem.what());
        const bool asks = static_cast<Function>(request.function) == Function::information;
        answer_[0] = static_cast<std::uint32_t>(asks ? card_error::no_card : card_error::not_ready);
    }
    board_.after(board_.timing().card(bytes_moved_), [this] { finish(); });
}

void Cards::finish() {
    for (const Copy& it : copies_) board_.copy(it.address, it.data);
    const Request request = std::move(waiting_.front());
    waiting_.pop_front();
    // The original's answer is always the same three words; only the first call fills in the versions.
    Bytes answer = words({answer_[0], answer_[1], answer_[2]});
    answer.resize(std::min<std::size_t>(answer.size(), request.answer_size));
    board_.answer(request.number, std::move(answer));
    busy_ = !waiting_.empty();
    if (busy_) board_.after(0, [this] { start(); });
}

std::int32_t Cards::run(std::uint32_t function) {
    switch (static_cast<Function>(function)) {
    case Function::start:
        answer_[1] = server_version;
        answer_[2] = manager_version;
        return 0;
    case Function::information: return serve_information();
    case Function::open: return open(field(0), field(4), name_sent(), word(packet_, by_name_flags));
    case Function::close: return close(field(0));
    case Function::seek: return seek(field(0), field(by_handle_offset), field(by_handle_origin));
    case Function::read: return serve_read();
    case Function::write: return serve_write();
    case Function::flush: return flush(field(0));
    case Function::change_directory: return serve_change_directory();
    case Function::list: return serve_list();
    case Function::set_information: return serve_set_information();
    case Function::remove: return remove(field(0), field(4), name_sent(), word(packet_, by_name_flags));
    case Function::format: return format(field(4), field(8), false);
    case Function::unformat: return format(field(4), field(8), true);
    case Function::free_entries: return free_entries(field(0), field(4), name_sent());
    case Function::priority: {
        const std::int32_t priority = field(by_handle_origin);
        return priority >= 9 && priority < 124 ? 0 : card_error::bad_priority;
    }
    case Function::slots: return 1; // SIO2MAN's answer without a multitap
    }
    // The original does not know it either, and answers with the result of the call before.
    ae3::odd(no_such(server, function));
    return static_cast<std::int32_t>(answer_[0]);
}

// --- MCSERV --------------------------------------------------

std::int32_t Cards::serve_information() {
    constexpr std::size_t type_at = 0, free_at = 4, formatted_at = 144;
    const int port = field(4), slot = field(8);
    const bool wants_formatted = field(by_handle_size) != 0, wants_free = field(by_handle_offset) != 0,
               wants_type = field(by_handle_origin) != 0;
    const std::int32_t result = look_at(port, slot);
    const Card& card = cards_[static_cast<std::size_t>(port)];
    const bool ready = slot == 0 && card.ready, formatted = ready && card.formatted > 0;

    // The original copies 192 bytes of its stack, whatever is in them. Here everything that it does not fill is 0.
    Bytes block(edges_size);
    constexpr std::uint32_t playstation2_card = 2;
    if (wants_type && ready) put(block, type_at, playstation2_card);
    if (result >= card_error::changed) {
        if (wants_free && formatted) put(block, free_at, card.files.free_clusters());
        if (wants_formatted && formatted) put(block, formatted_at, std::uint32_t{1});
    }
    copy(word(packet_, by_handle_parameter), block);
    return result;
}

// The main processor's cache works in lines of 64 bytes. What does not fill a line at both ends goes into a block of
// its
// own, and the library puts it in place.
std::int32_t Cards::serve_read() {
    constexpr std::uint32_t line = 64;
    constexpr std::size_t head_at = 16, tail_at = 80;
    const int number = field(0);
    std::uint32_t to = word(packet_, by_handle_buffer);
    const std::int32_t wanted = field(by_handle_size);
    if (wanted < 0) unfinished("reading " + std::to_string(wanted) + " bytes");

    std::uint32_t left = static_cast<std::uint32_t>(wanted);
    std::uint32_t head = left <= line ? left : ((to - 1) & ~(line - 1)) - (to - line);
    left -= head;
    std::uint32_t tail = left % line;
    left -= tail;
    std::uint32_t head_to = 0, tail_to = tail ? to + head + left : 0;
    std::uint32_t total = 0;
    Bytes edges(edges_size);
    const auto part = [&](std::size_t at, std::uint32_t size) { return std::span(edges).subspan(at, size); };

    const std::int32_t result = [&]() -> std::int32_t {
        if (head) {
            const std::int32_t got = read(number, part(head_at, head));
            if (got < 0) {
                head = tail = 0;
                return got;
            }
            total = static_cast<std::uint32_t>(got);
            head_to = to;
            to += total;
            if (total != head) {
                head = total;
                tail = 0;
                return 0;
            }
        }
        while (left) {
            const std::uint32_t piece = std::min(left, staging_size);
            const std::int32_t answer = read(number, std::span(staging_).first(piece));
            if (answer < 0) {
                tail = 0;
                return answer;
            }
            const auto got = static_cast<std::uint32_t>(answer);
            std::uint32_t direct = got;
            if (got != piece) { // the end of the file: its last bytes do not fill a line either
                tail = got % line;
                direct = got - tail;
                if (tail) {
                    tail_to = to + direct;
                    std::ranges::copy(std::span(staging_).subspan(direct, tail), part(tail_at, tail).begin());
                }
            }
            if (direct) copy(to, std::span(staging_).first(direct));
            total += got;
            left -= got;
            to += got;
            if (got != piece) return 0;
        }
        if (tail) {
            const std::int32_t got = read(number, part(tail_at, tail));
            if (got < 0) {
                tail = 0;
                return got;
            }
            total += static_cast<std::uint32_t>(got);
            tail = static_cast<std::uint32_t>(got);
        }
        return 0;
    }();

    put(edges, 0, head);
    put(edges, 4, tail);
    put(edges, 8, head_to);
    put(edges, 12, tail_to);
    copy(word(packet_, by_handle_parameter), edges);
    return result != 0 ? result : static_cast<std::int32_t>(total);
}

std::int32_t Cards::serve_write() {
    const int number = field(0);
    // The first bytes, up to an address that can be divided by 16, come with the packet.
    const std::int32_t with_packet = field(by_handle_origin);
    std::int32_t left = field(by_handle_size);
    std::uint32_t from = word(packet_, by_handle_buffer);
    if (with_packet < 0 || with_packet > static_cast<std::int32_t>(packet_.size() - inline_offset) || left < 0)
        unfinished("writing " + std::to_string(with_packet) + " and " + std::to_string(left) + " bytes");
    std::int32_t total = 0;
    if (with_packet) {
        total = write(number, View(packet_).subspan(inline_offset, static_cast<std::size_t>(with_packet)));
        if (total != with_packet) return total;
    }
    while (left) {
        const std::int32_t piece = std::min(left, static_cast<std::int32_t>(staging_size));
        const auto part = std::span(staging_).first(static_cast<std::size_t>(piece));
        board_.read_main(from, part);
        const std::int32_t written = write(number, part);
        if (written != piece) return written < 0 ? written : total + written;
        total += piece;
        left -= piece;
        from += static_cast<std::uint32_t>(piece);
    }
    return total;
}

std::int32_t Cards::serve_list() {
    const int port = field(0), slot = field(4);
    std::uint32_t flags = word(packet_, by_name_flags) & 0xFFFF;
    const std::int32_t most = field(by_name_count);
    std::uint32_t to = word(packet_, by_name_table);
    if (most < 0) return list_next(port, slot, flags, true, {}); // only counts
    std::int32_t count = 0;
    for (; count < most; ++count) {
        const auto entry = std::span(staging_).first(entry_size);
        const std::int32_t got = list_next(port, slot, flags, false, entry);
        if (got < 0) return got;
        if (got == 0) break;
        copy(to, entry);
        to += entry_size;
        flags = 1; // go on
    }
    return count;
}

std::int32_t Cards::serve_change_directory() {
    const std::int32_t result = change_directory(field(0), field(4), name_sent());
    copy(word(packet_, by_name_table), std::span(staging_).first(path_size)); // also if it did not work
    return result;
}

std::int32_t Cards::serve_set_information() {
    const auto information = std::span(staging_).first(entry_size);
    board_.read_main(word(packet_, by_name_table), information);
    return set_information(field(0), field(4), name_sent(), information, word(packet_, by_name_flags));
}

// --- MCMAN: is there a card? --------------------------------------------------

void Cards::close_all(int port, int slot) {
    for (Handle& it : handles_)
        if (it.port == port && it.slot == slot) it.used = false;
}

void Cards::forget(int port, int slot) {
    if (slot != 0) return;
    Card& card = cards_[static_cast<std::size_t>(port)];
    if (card.ready) {
        card.ready = false;
        card.formatted = 0;
        close_all(port, slot);
    }
    card.folder.clear();
}

std::string Cards::folder_of(int port, int slot) {
    if (slot != 0) return {}; // slots 1 to 3 are those of a multitap, and there is none
    std::string folder = board_.outside().card_folder(static_cast<unsigned>(port));
    Card& card = cards_[static_cast<std::size_t>(port)];
    if (!folder.empty() && !card.folder.empty() && folder != card.folder &&
            board_.outside().is_same_card(card.folder, folder)) {
        card.files.move_to(folder);
        card.folder = folder;
    }
    return folder;
}

std::int32_t Cards::look_at(int port, int slot) {
    if (port < 0 || port >= ports || slot < 0 || slot > 3)
        unfinished("port " + std::to_string(port) + ", slot " + std::to_string(slot));
    const std::string folder = folder_of(port, slot);
    if (folder.empty()) {
        forget(port, slot);
        return card_error::no_card;
    }
    Card& card = cards_[static_cast<std::size_t>(port)];
    // The game asks in every picture while one of its menus for the card is open. After a pause somebody may have put
    // saves into the folder, or taken some away. For the game that is another card in the slot, and it looks at all of it.
    const std::uint64_t asked = std::exchange(card.asked, board_.now());
    const bool in_use = std::ranges::any_of(handles_, [&](const Handle& it) { return it.used && it.port == port && it.slot == slot; });
    const auto changed = [&] {
        if (board_.now() - asked <= second || in_use) return false;
        const bool result = [&] {
            const FilesInUse in_use_now(board_.outside());
            return card.files.changed_by_others();
        }();
        if (result) board_.outside().note("The folder of the memory card has changed: " + folder);
        return result;
    };
    if (card.folder == folder && card.formatted != 0 && !changed()) {
        card.ready = true;
        return 0;
    }
    if (card.folder != folder) close_all(port, slot);
    // A folder that cannot be read is no card for the game. The console has nothing like it; its answer for a card that
    // does not come to an answer is the same. The game then says so in its own words, and nothing is written.
    const auto nothing_there = [&] {
        forget(port, slot);
        return card_error::no_card;
    };
    if (board_.now() < card.not_before) return nothing_there();
    const bool good = [&] {
        const FilesInUse in_use_now(board_.outside());
        return card.files.load(folder, clock());
    }();
    if (!good) {
        card.not_before = board_.now() + second;
        if (std::exchange(card.problem, card.files.problem()) != card.problem)
            board_.outside().note("The memory card cannot be used: " + card.problem);
        return nothing_there();
    }
    card.problem.clear();
    card.folder = folder;
    card.current = {};
    card.ready = true;
    card.formatted = card.files.formatted() ? 1 : card_error::not_formatted;
    return card.files.formatted() ? card_error::changed : card_error::not_formatted;
}

std::int32_t Cards::check(int port, int slot) {
    if (port < 0 || port >= ports || slot < 0 || slot > 3)
        unfinished("port " + std::to_string(port) + ", slot " + std::to_string(slot));
    Card& card = cards_[static_cast<std::size_t>(port)];
    const std::string folder = folder_of(port, slot);
    if (folder.empty() || folder != card.folder || card.formatted == 0) {
        forget(port, slot);
        return card_error::not_ready;
    }
    card.ready = true;
    return card.formatted > 0 ? 0 : card_error::not_formatted;
}

CardTime Cards::clock() {
    const ae3::DateTime now = board_.outside().now();
    return {0,
            static_cast<std::uint8_t>(now.second),
            static_cast<std::uint8_t>(now.minute),
            static_cast<std::uint8_t>(now.hour),
            static_cast<std::uint8_t>(now.day),
            static_cast<std::uint8_t>(now.month),
            static_cast<std::uint8_t>(now.year & 0xFF),
            static_cast<std::uint8_t>(now.year >> 8)};
}

std::int32_t Cards::save(int port, std::int32_t result) {
    std::vector<CardPlace> unfinished_files;
    for (const Handle& it : handles_)
        if (it.used && it.changed && it.port == port && it.slot == 0) unfinished_files.push_back(it.place);
    CardFolder& files = cards_[static_cast<std::size_t>(port)].files;
    const bool good = [&] {
        const FilesInUse in_use_now(board_.outside());
        return files.save(unfinished_files);
    }();
    if (good) {
        board_.outside().card_written(static_cast<unsigned>(port));
        return result;
    }
    board_.outside().note("The memory card could not be written: " + files.problem());
    close_all(port, 0); // as the original does after every error of the card itself
    // The folder is right and the memory is not: a file that was not complete must never replace the old one later. So the
    // folder is read again before anything else happens.
    cards_[static_cast<std::size_t>(port)].formatted = 0;
    return card_error::not_written;
}

// --- MCMAN: names --------------------------------------------------

// Looks for the first part of `name` in `directory`, which is the entry of one. A ".." makes it the entry of that one.
// The answers are those of find().
std::int32_t Cards::find_in(Card& card, CardEntry& directory, std::string_view name, Found* found) {
    CardFolder& files = card.files;
    const std::string_view part = name.substr(0, name.find('/'));
    const bool wants_free = found && found->free >= 0;
    bool there = false;
    if (part == "." || part == "..") {
        CardEntry self = files.entry({directory.content, 0});
        if (part == "..") self = files.entry({self.content, 0});
        const CardPlace place{self.content, self.index};
        if (found) found->place = place;
        if (part == "..") directory = files.entry(place);
        there = true;
        if (!wants_free) return 0;
    }
    if (wants_free) found->free = static_cast<int>(directory.length);
    const int content = directory.content;
    for (int i = 0; i < static_cast<int>(directory.length); ++i) {
        const CardEntry& entry = files.entry({content, i});
        if (!entry.is(card_mode::exists)) {
            if (wants_free) found->free = std::min(found->free, i);
            continue;
        }
        if (there || entry.name != part) continue;
        there = true;
        if (entry.is(card_mode::hidden)) return 2;
        if (found) found->place = {content, i};
        if (!wants_free) break;
    }
    return there ? 0 : 1;
}

std::int32_t Cards::find(Card& card, const std::string& name, Found& found, CardEntry*& entry) {
    CardFolder& files = card.files;
    std::string_view left = name;
    CardPlace here = card.current;
    if (!left.empty() && left[0] == '/') {
        left.remove_prefix(1);
        here = {};
    }
    CardEntry directory = files.entry(here);
    // The current directory can be deleted, and a file can take its entry. The original would take the bytes of that
    // file for
    // entries.
    if (!directory.is(card_mode::folder)) return 2;
    if (left.empty()) {
        if (!directory.is(card_mode::exists)) return 2;
        if (directory.is(card_mode::hidden)) return 3;
        (void)find_in(card, directory, ".", &found);
        entry = &files.entry(found.place);
        return 0;
    }
    for (;;) {
        if (!directory.is(card_mode::readable | card_mode::executable)) return card_error::denied;
        const std::int32_t result = find_in(card, directory, left, &found);
        const std::size_t slash = left.find('/');
        if (result != 0) {
            if (slash != std::string_view::npos) return 2;
            found.place = here;
            return result == 1 ? 1 : 3;
        }
        if (slash == std::string_view::npos || slash + 1 == left.size()) {
            entry = &files.entry(found.place);
            return 0;
        }
        left.remove_prefix(slash + 1);
        here = found.place;
        directory = files.entry(here);
        if (!directory.is(card_mode::folder)) return 2;
    }
}

// --- MCMAN: files --------------------------------------------------

Cards::Handle* Cards::handle(int number) {
    if (number < 0 || number >= handles || !handles_[static_cast<std::size_t>(number)].used) return nullptr;
    return &handles_[static_cast<std::size_t>(number)];
}

std::int32_t Cards::open(int port, int slot, const std::string& name, std::uint32_t flags) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    if (name.empty()) return card_error::no_entry;
    if (flags & open_flag::makes) {
        flags |= open_flag::write;
        if (last_part(name).size() >= name_size) return card_error::no_entry;
    }
    if (has_wildcards(name)) return card_error::no_entry;
    const auto unused = std::ranges::find(handles_, false, &Handle::used);
    if (unused == handles_.end()) return card_error::no_handle;
    const int number = static_cast<int>(unused - handles_.begin());

    Card& card = cards_[static_cast<std::size_t>(port)];
    const bool makes = (flags & open_flag::makes) != 0;
    *unused = {};
    Found found;
    found.free = makes ? 0 : -1;
    CardEntry* there = nullptr;
    std::int32_t result = find(card, name, found, there);
    bytes_moved_ += CardFolder::cluster_size;
    if (result < 0) return result;
    if (flags == 0 && (!there || !there->is(card_mode::exists))) result = 1;
    if (result == 2) return card_error::no_entry;
    if (result == 3) return card_error::denied;
    if (result == 0 && (flags & open_flag::folder)) return card_error::no_entry;
    if (result == 1) {
        // Directories only in the root, and at most 18 entries in one that lies deeper.
        if ((flags & open_flag::folder) && found.place != CardPlace{}) return card_error::denied;
        if (makes && found.free >= 20 && found.place.folder != CardFolder::root) return card_error::denied;
        if (!makes) return card_error::no_entry;
    }

    Handle& it = *unused;
    it.port = port;
    it.slot = slot;
    it.may_read = (flags & open_flag::read) != 0;
    it.may_write = (flags & open_flag::write) != 0;
    it.place = found.place;
    if (result == 1) {
        it.directory = found.place;
        return create(number, found, last_part(name), flags);
    }

    const CardEntry entry = *there;
    if (it.may_write && !entry.is(card_mode::writable)) return card_error::denied;
    if (it.may_read && !entry.is(card_mode::readable)) return card_error::denied;
    const CardEntry& self = card.files.entry({found.place.folder, 0});
    it.directory = {self.content, self.index};
    if (entry.is(card_mode::folder) || !(flags & open_flag::create)) return open_existing(number, entry, flags);

    for (const Handle& other : handles_)
        if (other.used && other.port == port && other.slot == slot && other.place == found.place && other.may_write)
            return card_error::denied;
    if (entry.name == last_part(name)) remember(it, entry);
    if (remove_entry(port, slot, found.place) != 0) {
        // This error closes every handle. A later save must not publish any of their unfinished writes.
        for (Handle& pending : handles_) {
            if (!pending.used || !pending.changed || pending.port != port || pending.slot != slot) continue;
            if (pending.previous.is(card_mode::exists)) restore(pending);
            else {
                card.files.release(pending.content);
                card.files.entry(pending.place) = {};
            }
        }
        close_all(port, slot);
        return card_error::not_deleted;
    }
    found.host = entry.host;
    found.free = std::min(found.free, found.place.index);
    return create(number, found, last_part(name), flags);
}

std::int32_t Cards::open_existing(int number, const CardEntry& entry, std::uint32_t flags) {
    Handle& it = handles_[static_cast<std::size_t>(number)];
    if (entry.is(card_mode::folder)) {
        if (!entry.is(card_mode::readable | card_mode::executable)) return card_error::denied;
        it.may_read = it.may_write = false;
    } else if (flags & open_flag::write) {
        for (const Handle& other : handles_)
            if (other.used && other.port == it.port && other.slot == it.slot && other.place == it.place &&
                    other.may_write)
                return card_error::denied;
    }
    it.content = entry.content;
    it.size = static_cast<std::int32_t>(entry.length);
    it.used = true;
    return number;
}

std::int32_t Cards::create(int number, Found found, const std::string& name, std::uint32_t flags) {
    Handle& it = handles_[static_cast<std::size_t>(number)];
    CardFolder& files = cards_[static_cast<std::size_t>(it.port)].files;
    const CardEntry before = files.entry(it.directory);
    const int inside = before.content;
    const CardPlace place{inside, found.free};
    std::uint32_t length = before.length;
    if (length == static_cast<std::uint32_t>(found.free)) {
        // After an attempt that found the card full, the directory may have the room already.
        while (files.content(inside).entries.size() <= length)
            if (grow(it.port, inside, nullptr) < 0) return card_error::full;
        ++length;
    }
    int content = -1;
    const bool folder = (flags & open_flag::folder) != 0;
    if (folder) {
        content = grow(it.port, -1, nullptr);
        if (content < 0) return card_error::full;
    }
    const CardTime now = clock();
    CardEntry& entry = files.entry(place);
    entry = {};
    entry.created = entry.modified = now;
    entry.content = content;
    entry.mode = static_cast<std::uint16_t>(card_mode::exists | card_mode::always | 7 | (flags & open_flag::special) |
                                            (folder ? card_mode::folder : card_mode::file));
    files.set_name(place, name);
    // So that the old file stays until this one is complete. Not if the name changes, as "NAME/" does: it becomes empty.
    if (!found.host.empty() && CardFolder::card_name(found.host) == name) entry.host = found.host;
    if (folder) {
        entry.length = 2;
        std::vector<CardEntry>& entries = files.content(content).entries;
        CardEntry& self = entries[0];
        self.mode = card_mode::exists | card_mode::always | card_mode::folder | 7;
        self.created = self.modified = now;
        self.content = inside;
        self.index = found.free;
        self.name = ".";
        const CardEntry& above = files.entry({inside, 0});
        CardEntry& parent = entries[1];
        parent = self;
        parent.created = parent.modified = above.created;
        parent.content = above.content;
        parent.index = above.index;
        parent.name = "..";
    }
    CardEntry& directory = files.entry(it.directory);
    directory.length = length;
    directory.modified = now;
    bytes_moved_ += CardFolder::cluster_size * (folder ? 3 : 2);
    if (folder) return save(it.port, 0);

    it.place = place;
    it.used = it.changed = true; // so that the folder of the computer waits for its close
    {
        const FilesInUse in_use_now(board_.outside());
        if (files.defer_index(place)) return number;
    }
    return save(it.port, number);
}

void Cards::remember(Handle& it, const CardEntry& entry) {
    it.previous_place = it.place;
    it.previous = entry;
    if (entry.content >= 0) it.previous_content = cards_[static_cast<std::size_t>(it.port)].files.content(entry.content);
}

// Another open file must leave enough room to put back each unfinished replacement.
// The replacement itself can use the clusters of its predecessor.
int Cards::grow(int port, int content, const Handle* writer) {
    CardFolder& files = cards_[static_cast<std::size_t>(port)].files;
    std::uint32_t reserved = 0;
    for (const Handle& other : handles_) {
        if (!other.used || other.port != port || &other == writer || !other.previous_content.clusters) continue;
        const auto taken = other.content < 0 ? 0u : files.content(other.content).clusters;
        if (taken < other.previous_content.clusters) reserved += other.previous_content.clusters - taken;
    }
    return files.free_clusters() <= reserved ? -1 : files.grow(content, !writer);
}

void Cards::restore(Handle& it) {
    CardFolder& files = cards_[static_cast<std::size_t>(it.port)].files;
    files.release(it.content);
    files.restore(it.previous.content, std::move(it.previous_content));

    // Creation may have used an earlier gap. Do not displace a neighbour that has since taken the old slot.
    CardPlace place = it.place;
    CardEntry& changed = files.entry(place);
    it.previous.name = changed.name;
    it.previous.host = changed.host;
    if (!files.entry(it.previous_place).is(card_mode::exists)) {
        changed = {};
        place = it.previous_place;
    }
    files.entry(place) = std::move(it.previous);
    for (Handle& reader : handles_) {
        if (!reader.used || reader.port != it.port || reader.place != it.place) continue;
        reader.place = place;
        reader.content = files.entry(place).content;
        reader.size = static_cast<std::int32_t>(files.entry(place).length);
    }
}

void Cards::update_entry(Handle& it) {
    CardFolder& files = cards_[static_cast<std::size_t>(it.port)].files;
    const CardTime now = clock();
    CardEntry& entry = files.entry(it.place);
    if (it.changed) entry.mode &= static_cast<std::uint16_t>(~card_mode::closed);
    else entry.mode |= card_mode::closed;
    entry.modified = now;
    entry.content = it.content;
    entry.length = static_cast<std::uint32_t>(it.size);
    files.entry(it.directory).modified = now;
    bytes_moved_ += CardFolder::cluster_size;
}

std::int32_t Cards::close(int number) {
    Handle* it = handle(number);
    if (!it) return card_error::no_entry;
    it->used = false;
    if (const std::int32_t error = check(it->port, it->slot); error != 0) return error;
    if (!it->changed) return 0;
    it->changed = false;
    it->previous_content = {};
    update_entry(*it);
    return save(it->port, 0);
}

std::int32_t Cards::flush(int number) {
    Handle* it = handle(number);
    if (!it) return card_error::no_entry;
    if (const std::int32_t error = check(it->port, it->slot); error != 0) return error;
    if (!it->changed) return 0;
    it->changed = false;
    it->previous = {};
    it->previous_content = {};
    update_entry(*it);
    return save(it->port, 0);
}

std::int32_t Cards::seek(int number, std::int32_t offset, std::int32_t origin) {
    Handle* it = handle(number);
    if (!it) return card_error::no_entry;
    if (const std::int32_t error = check(it->port, it->slot); error != 0) return error;
    // 0 is the beginning, 2 the end, and everything else the place where it stands.
    const std::int32_t base = origin == 0 ? 0 : origin == 2 ? it->size : it->position;
    const auto sum = static_cast<std::int32_t>(static_cast<std::uint32_t>(base) + static_cast<std::uint32_t>(offset));
    return it->position = std::max(sum, 0);
}

std::int32_t Cards::read(int number, std::span<std::uint8_t> to) {
    Handle* it = handle(number);
    if (!it) return card_error::no_entry;
    if (!it->may_read) return card_error::denied;
    if (const std::int32_t error = check(it->port, it->slot); error != 0) return error;
    if (it->position >= it->size) return 0;
    const std::int32_t count = std::min(static_cast<std::int32_t>(to.size()), it->size - it->position);
    if (count == 0) return 0;
    const Bytes& bytes = cards_[static_cast<std::size_t>(it->port)].files.content(it->content).bytes;
    std::ranges::copy(View(bytes).subspan(static_cast<std::size_t>(it->position), static_cast<std::size_t>(count)),
            to.begin());
    it->position += count;
    bytes_moved_ += static_cast<std::uint32_t>(count);
    return count;
}

std::int32_t Cards::write(int number, View from) {
    Handle* it = handle(number);
    if (!it) return card_error::no_entry;
    if (!it->may_write) return card_error::denied;
    if (const std::int32_t error = check(it->port, it->slot); error != 0) return error;
    CardFolder& files = cards_[static_cast<std::size_t>(it->port)].files;
    if (!from.empty() && !it->changed) {
        remember(*it, files.entry(it->place));
        it->changed = true;
        update_entry(*it);
    }
    std::size_t done = 0;
    while (done < from.size()) {
        const auto position = static_cast<std::uint32_t>(it->position);
        while (it->content < 0 || files.content(it->content).bytes.size() <= position) {
            const int grown = grow(it->port, it->content, it);
            if (grown < 0) {
                it->used = false;
                if (it->previous.is(card_mode::exists)) {
                    // The old file is still on disk. Discard every transfer since open or flush.
                    restore(*it);
                    return card_error::full;
                }
                // A new file keeps the size it had before this call, as on the original card.
                return save(it->port, card_error::full);
            }
            if (it->content < 0) {
                it->content = grown;
                update_entry(*it);
            }
        }
        CardContent& content = files.content(it->content);
        const std::uint32_t in_cluster = CardFolder::cluster_size - position % CardFolder::cluster_size;
        const std::size_t count = std::min<std::size_t>(in_cluster, from.size() - done);
        std::ranges::copy(from.subspan(done, count), content.bytes.begin() + static_cast<std::ptrdiff_t>(position));
        ++content.version;
        done += count;
        it->position += static_cast<std::int32_t>(count);
        it->size = std::max(it->size, it->position);
    }
    update_entry(*it);
    bytes_moved_ += static_cast<std::uint32_t>(done);
    const auto written = static_cast<std::int32_t>(done);
    return it->changed ? written : save(it->port, written);
}

// --- MCMAN: directories --------------------------------------------------

std::int32_t Cards::list_next(int port, int slot, std::uint32_t flags, bool count_only, std::span<std::uint8_t> to) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    const std::string name = name_sent();
    if (name.empty()) return card_error::no_entry;
    Card& card = cards_[static_cast<std::size_t>(port)];
    CardFolder& files = card.files;
    if (flags == 0) {
        const std::string path = name.substr(0, path_size - 1);
        const std::size_t slash = path.rfind('/');
        const std::string folder = slash == std::string::npos ? "" : slash == 0 ? "/" : path.substr(0, slash);
        pattern_offset_ = slash == std::string::npos ? 0 : slash + 1;
        Found found;
        CardEntry* entry = nullptr;
        const std::int32_t result = find(card, folder, found, entry);
        if (result != 0) return result < 0 ? result : card_error::no_entry;
        // The original notices a file because no directory in it points back.
        if (!entry->is(card_mode::folder)) return card_error::not_empty;
        listed_ = entry->content;
        listed_length_ = entry->length;
        list_position_ = listed_ == CardFolder::root ? 2 : 0; // the root shows no "." and ".."
        bytes_moved_ += CardFolder::cluster_size;
    } else if (listed_ < 0) {
        return card_error::no_entry;
    }

    const std::string pattern = text(packet_, name_offset + pattern_offset_, path_size);
    std::int32_t count = 0;
    while (list_position_ < listed_length_) {
        const auto index = static_cast<int>(list_position_++);
        const CardEntry* entry = &files.entry({listed_, index});
        if (!entry->is(card_mode::exists) || entry->is(card_mode::hidden) || !matches(entry->name, pattern)) continue;
        ++count;
        if (count_only) continue;

        const std::string shown = entry->name;
        if (index < 2) { // instead of "." and ".." the real entries of the two, where they stand
            const CardEntry* self = &files.entry({listed_, 0});
            if (index == 1) self = &files.entry({self->content, 0});
            entry = &files.entry({self->content, self->index});
        }
        std::ranges::fill(to, std::uint8_t{0});
        put_time(to, 0, entry->created);
        put_time(to, 8, entry->modified);
        if (!entry->is(card_mode::folder)) put(to, 16, entry->length);
        put(to, 20, entry->mode);
        put(to, 22, entry->unused);
        put(to, 24, entry->attributes);
        const std::string& written = index == 0 ? "." : index == 1 ? ".." : shown;
        std::ranges::copy(written.substr(0, name_size), to.begin() + 32);
        bytes_moved_ += CardFolder::cluster_size / CardFolder::entries_in_cluster;
        break;
    }
    return count;
}

std::int32_t Cards::change_directory(int port, int slot, const std::string& name) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    if (name.empty() || has_wildcards(name)) return card_error::no_entry;
    Card& card = cards_[static_cast<std::size_t>(port)];
    CardFolder& files = card.files;
    Found found;
    CardEntry* entry = nullptr;
    const std::int32_t result = find(card, name, found, entry);
    if (result != 0) return result < 0 ? result : card_error::no_entry;
    if (!entry->is(card_mode::folder)) return card_error::not_empty;
    card.current = found.place;

    // Its path from the root. The original puts it together in place, and leaves the bytes behind it as they were.
    const auto prepend = [&](const std::string& part) {
        const std::string old = text(staging_, 0, path_size);
        if (old.empty()) {
            std::fill_n(staging_.begin(), name_size + 1, std::uint8_t{0});
            std::ranges::copy(part, staging_.begin());
            return;
        }
        const std::string all = part + '/' + old;
        std::ranges::copy(all, staging_.begin());
        staging_[all.size()] = 0;
    };
    staging_[0] = 0;
    CardPlace place = found.place;
    while (files.entry(place).name != ".") {
        prepend(files.entry(place).name);
        const CardEntry& self = files.entry({place.folder, 0});
        place = {self.content, self.index};
    }
    const std::string all = '/' + text(staging_, 0, path_size);
    std::ranges::copy(all, staging_.begin());
    staging_[all.size()] = 0;
    return 0;
}

std::int32_t Cards::set_information(int port, int slot, const std::string& name, View information,
        std::uint32_t flags) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    if (name.empty()) return card_error::no_entry;
    if (is_dots(last_part(name))) return card_error::denied;
    Card& card = cards_[static_cast<std::size_t>(port)];
    CardFolder& files = card.files;
    Found found;
    CardEntry* entry = nullptr;
    const std::int32_t result = find(card, name, found, entry);
    if (result == 3) return card_error::denied;
    if (result != 0) return result < 0 ? result : card_error::no_entry;
    if (found.place.folder == CardFolder::root && found.place.index < 2) return card_error::denied;

    const std::string new_name = text(information, 32, name_size);
    if (flags & set_flag::name) {
        if (new_name.size() >= name_size || is_dots(new_name) || new_name.empty() ||
                new_name.find('/') != std::string::npos ||
            found.place.index < 2 || has_wildcards(new_name))
            return card_error::no_entry;
        const CardEntry& self = files.entry({found.place.folder, 0});
        CardEntry directory = files.entry({self.content, self.index});
        const std::int32_t taken = find_in(card, directory, new_name, nullptr);
        if (taken == 0) return card_error::no_entry;
        if (taken == 2) return card_error::denied;
    }
    if (flags & set_flag::attributes) entry->attributes = word(information, 24);
    if ((flags & (set_flag::mode | set_flag::mode_too)) && entry->is(card_mode::folder)) { // files keep theirs
        const auto wanted = get<std::uint16_t>(information, 20);
        entry->mode = static_cast<std::uint16_t>((entry->mode & ~changeable_mode) | (wanted & changeable_mode));
    }
    if (flags & set_flag::created) entry->created = get_time(information, 0);
    if (flags & set_flag::modified) entry->modified = get_time(information, 8);
    if (flags & set_flag::name) files.rename(found.place, new_name);
    bytes_moved_ += CardFolder::cluster_size;
    return save(port, 0);
}

std::int32_t Cards::remove(int port, int slot, const std::string& name, std::uint32_t flags) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    if (name.empty()) return card_error::no_entry;
    if (is_dots(last_part(name))) return card_error::denied;
    if (flags) unfinished("bringing back a deleted file"); // the library always sends 0
    if (has_wildcards(name)) return card_error::no_entry;
    Card& card = cards_[static_cast<std::size_t>(port)];
    CardFolder& files = card.files;
    Found found;
    CardEntry* entry = nullptr;
    const std::int32_t result = find(card, name, found, entry);
    bytes_moved_ += CardFolder::cluster_size;
    if (result == 3) return card_error::denied;
    if (result != 0) return result < 0 ? result : card_error::no_entry;
    if (!entry->is(card_mode::writable)) return card_error::denied;
    if (entry->content == CardFolder::root) return card_error::no_entry;
    if (entry->is(card_mode::folder)) {
        const std::vector<CardEntry>& entries = files.content(entry->content).entries;
        for (std::uint32_t i = 2; i < entry->length; ++i)
            if (entries[i].is(card_mode::exists)) return card_error::not_empty;
    }
    if (const std::int32_t error = remove_entry(port, slot, found.place); error != 0) return error;
    bytes_moved_ += CardFolder::cluster_size;
    return save(port, 0);
}

std::int32_t Cards::remove_entry(int port, int slot, CardPlace place) {
    CardFolder& files = cards_[static_cast<std::size_t>(port)].files;
    CardEntry& entry = files.entry(place);
    // Meant for "." and "..", but it hits every name that begins with two dots.
    if (entry.name.starts_with("..") || entry.name == ".") return card_error::no_entry;
    for (const Handle& it : handles_)
        if (it.used && it.port == port && it.slot == slot && it.place == place) return card_error::denied;
    entry.mode &= static_cast<std::uint16_t>(~card_mode::exists);
    if (entry.content >= 0) files.release(entry.content);
    return 0;
}

std::int32_t Cards::free_entries(int port, int slot, const std::string& name) {
    if (const std::int32_t error = check(port, slot); error != 0) return error;
    if (name.empty()) return card_error::no_entry;
    Card& card = cards_[static_cast<std::size_t>(port)];
    Found found;
    CardEntry* entry = nullptr;
    const std::int32_t result = find(card, name, found, entry);
    if (result != 0) return result < 0 ? result : card_error::no_entry;
    if (!entry->is(card_mode::folder)) {
        // The original takes the file's bytes for entries, and stops with this where the file ends.
        if (entry->length == 0) return 0;
        if (entry->length > 2) return card_error::no_entry;
        unfinished("counting the free entries of a file");
    }
    const std::vector<CardEntry>& entries = card.files.content(entry->content).entries;
    std::int32_t count = static_cast<std::int32_t>(entry->length & 1);
    for (std::uint32_t i = 0; i < entry->length; ++i) count += !entries[i].is(card_mode::exists);
    return count;
}

std::int32_t Cards::format(int port, int slot, bool only_erase) {
    if (port >= 0 && port < ports) close_all(port, slot);
    if (const std::int32_t error = check(port, slot); error < card_error::not_formatted) return error;
    Card& card = cards_[static_cast<std::size_t>(port)];
    bytes_moved_ += system_area;
    if (only_erase) {
        card.files.unformat();
        card.formatted = 0; // so that the next information looks at the card again
    } else {
        card.files.format(clock());
        card.formatted = 1;
    }
    card.current = {};
    return save(port, 0);
}

} // namespace services
