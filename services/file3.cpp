#include "file3.h"

#include "heap.h"
#include "timing.h"

#include <algorithm>
#include <span>
#include <utility>

namespace services {
namespace {

enum class Request : std::uint32_t {
    version = 1, open = 3, close = 4, cancel = 5, seek = 6, read = 7, file_number = 8, status = 9, list_directory = 10,
    load = 11, nothing = 12, pause = 13
};

constexpr std::uint32_t version_number = 0x0105, earlier_version_number = 0x0103;

// Results below zero
constexpr std::int32_t not_there = -2, bad_handle = -9, no_room = -12, busy = -16, too_many_files = -24;

// The packet of a request; what follows depends on the request.
constexpr std::uint32_t packet_size = 0, packet_request = 4, packet_client = 8, packet_client_id = 12, first_value = 16,
                        second_value = 20, third_value = 24, fourth_value = 28, packet_path = 32;

constexpr std::uint32_t state_bytes = 1080, earlier_state_bytes = 888; // the original keeps its own state in front of the ring
constexpr std::uint32_t earlier_path = 28; // of an open; that of a load is where FILE3 has it
constexpr std::uint32_t directory_mode = 0x1000, file_mode = 0x2000;
constexpr std::uint32_t status_bytes = 64, status_mode = 0, status_size = 8;
constexpr std::int32_t smallest_list = 260;
constexpr std::size_t named_in_a_note = 20; // files

[[noreturn]] void stop(const std::string& what) { throw std::runtime_error("FILE3: " + what); }

} // namespace

File3::File3(Board& board, Drive& drive, std::string, Format format)
    : board_(board), drive_(drive), earlier_(format == Format::file) {
    thread_ = run();
}

// ---- the thread and what wakes it ----------------------------------------------------------------------------------

void File3::wake() {
    if (const auto thread = std::exchange(asleep_, {})) thread.resume();
    if (thread_.done()) thread_.result(); // an error in it
}

void File3::wake_at(std::uint64_t cycle) {
    board_.at(cycle, waker());
}

std::function<void()> File3::waker() {
    return [this, alive = std::weak_ptr<int>(alive_)] { if (!alive.expired()) wake(); };
}

Task<void> File3::wait_for_requests() {
    if (!woken_) {
        waits_for_requests_ = true;
        co_await Sleep{*this};
    }
    woken_ = false;
}

bool File3::command(std::uint32_t command, View packet, std::uint32_t data, std::uint32_t size) {
    if (command == set_register) {
        const std::uint32_t index = word(packet, 0);
        if (index >= registers_.size()) stop("the software register " + std::to_string(index) + " does not exist");
        registers_[index] = word(packet, 4);
        if (index == ready && registers_[ready] != 0 && waits_for_requests_ && !listening_) {
            // The original looks once in every picture whether this register is set.
            waits_for_requests_ = false;
            const std::uint64_t picture = board_.timing().picture;
            wake_at(board_.timing().like_the_console ? (board_.now() / picture + 1) * picture : board_.now() + 1);
        }
        return true;
    }
    if (!listening_ || command != registers_[request_command]) return false;

    // The original does not look where the requests are: they lie behind those of the announcement before.
    if (size == 0) stop("an announcement without requests; they belong to it as its data");
    if (data != ring_write_) stop("requests that are not at the next free place in the ring");
    ring_write_ += size;
    if (ring_write_ >= ring_end_) ring_write_ = ring_;
    woken_ = true;
    if (std::exchange(waits_for_requests_, false)) wake_at(board_.now());
    return true;
}

Task<void> File3::run() {
    // Until the main processor has said everything; command() wakes the thread for this.
    waits_for_requests_ = true;
    co_await Sleep{*this};
    if (!set_up()) co_return;

    for (;;) {
        if (ring_read_ != ring_write_) {
            do {
                const std::uint32_t at = ring_read_;
                if (!handle(at)) break;
                const std::uint32_t next = next_in_ring(at);
                std::ranges::fill(board_.memory(at, std::min(field(at, packet_size), ring_end_ - at)), std::uint8_t{0});
                ring_read_ = next;
            } while (ring_read_ != ring_write_);
        } else if (!has_work()) {
            co_await wait_for_requests();
            continue;
        }
        // The original goes round and round as long as somebody waits for data, also when that needs another request
        // first, like the one that ends a pause. Nothing changes in these rounds, so the thread sleeps instead.
        if (!co_await serve_streams()) co_await wait_for_requests();
    }
}

bool File3::set_up() {
    const std::uint32_t ring_size = registers_[ring_bytes], sectors = registers_[buffer_sectors];
    const std::uint32_t state = earlier_ ? earlier_state_bytes : state_bytes;
    const std::uint32_t begin = board_.heap().allocate(state + ring_size + sectors * 2 * sector_bytes);
    if (begin == 0) { // the original takes itself out of memory
        send_register(buffer_sectors, 0);
        send_register(ready, 1);
        return false;
    }
    ring_ = ring_read_ = ring_write_ = begin + state;
    ring_end_ = ring_ + ring_size;
    buffer_ = ring_end_ + sectors * sector_bytes; // half of what is allocated stays unused
    std::ranges::fill(board_.memory(ring_, ring_size), std::uint8_t{0});
    index_.emplace(board_, registers_[index_address]);
    send_register(buffer_sectors, ring_);
    send_register(ready, 1);
    listening_ = true;
    return true;
}

// ---- answers -------------------------------------------------------------------------------------------------------

void File3::send_register(Register which, std::uint32_t value) { board_.command(set_register, words({which, value})); }

// The data goes first: when the game sees the answer, it is there.
void File3::send(std::uint32_t target, View data, const Status* status) {
    if (!data.empty()) board_.copy(target, data);
    Bytes packet = words({answer_.size, answer_.request, answer_.client, answer_.client_id,
                          static_cast<std::uint32_t>(answer_.result), answer_.ring_free_up_to, answer_.done,
                              answer_.status_target});
    if (status) {
        const std::size_t begin = packet.size();
        packet.resize(begin + status_bytes);
        put(packet, begin + status_mode, status->mode);
        put(packet, begin + status_size, status->size);
    }
    board_.command(registers_[answer_command], packet);
}

void File3::begin_answer(std::uint32_t at, bool done) {
    answer_.size = 32;
    answer_.request = field(at, packet_request);
    answer_.client = field(at, packet_client);
    answer_.client_id = field(at, packet_client_id);
    answer_.ring_free_up_to = next_in_ring(at);
    answer_.done = done;
    answer_.status_target = 0;
}

void File3::answer(std::int32_t result) {
    answer_.result = result;
    send();
}

// ---- requests ------------------------------------------------------------------------------------------------------

std::uint32_t File3::field(std::uint32_t at, std::uint32_t offset) const { return word(board_.memory(at + offset, 4),
    0); }

std::uint32_t File3::next_in_ring(std::uint32_t at) const {
    const std::uint32_t size = field(at, packet_size);
    if (size == 0) stop("a request of 0 bytes; the original hangs here");
    return at + size >= ring_end_ ? ring_ : at + size;
}

bool File3::handle(std::uint32_t at) {
    const auto request = static_cast<Request>(field(at, packet_request));
    switch (request) {
    case Request::version: begin_answer(at, true); answer(earlier_ ? earlier_version_number : version_number); break;
    case Request::open: begin_answer(at, true); answer(open(at)); break;
    case Request::close: begin_answer(at, true); answer(close(at)); break;
    case Request::cancel:
        begin_answer(at, true);
        answer_.result = cancel(at);
        if (answer_.result == 0) send(); // nobody hears that there was nothing to cancel
        break;
    case Request::seek: begin_answer(at, true); answer(seek(at)); break;
    case Request::read:
    case Request::load: { // answered at once, and again with each piece of the data
        begin_answer(at, false);
        const std::int32_t result = request == Request::read ? read(at) : load(at);
        answer_.result = result;
        if (request == Request::read && result == busy) return false;
        if (result < 0) answer_.done = 1;
        send();
        break;
    }
    case Request::file_number: begin_answer(at, true); answer(file_number(at)); break;
    case Request::status: begin_answer(at, true); status(at); break;
    case Request::list_directory: begin_answer(at, true); answer(list_directory(at)); break;
    case Request::nothing: begin_answer(at, true); answer(0); break;
    case Request::pause: begin_answer(at, true); answer(pause(at)); break;
    default: break; // the original goes on with the next one, without an answer
    }
    return true;
}

std::int32_t File3::open(std::uint32_t at) {
    Stream* const stream = add_stream();
    if (!stream) return too_many_files;
    const auto flags = static_cast<std::uint8_t>(earlier_ ? field(at, third_value) : field(at, second_value) >> 16);
    const std::uint32_t path = at + (earlier_ ? earlier_path : packet_path);
    if (!(flags & in_archive)) stop("open outside of the archive: " + text(board_.memory(path, 256), 0, 256));
    const std::int32_t file = find_file(path);
    if (file < 0) {
        remove_stream(*stream);
        return not_there;
    }
    const Stream place = *stream;
    *stream = {};
    stream->sectors = place.sectors;
    stream->id = place.id;
    stream->file = file;
    stream->flags = flags | reading;
    if (earlier_) return stream->id; // always the whole file
    stream->end = field(at, fourth_value);
    if (stream->end != 0) stream->position = field(at, third_value);
    else stream->pieces = field(at, third_value);
    return stream->id;
}

std::int32_t File3::close(std::uint32_t at) {
    Stream* const stream = find(field(at, first_value));
    if (!stream) return bad_handle;
    remove_stream(*stream);
    return 0;
}

// Ends what a request started. The file stays open, but its place is lost and nothing is read ahead.
std::int32_t File3::cancel(std::uint32_t at) {
    for (Stream& stream : std::span(streams_).first(count_)) {
        if (stream.client != field(at, packet_client) || stream.client_id != field(at, packet_client_id)) continue;
        stream.position = 0;
        stream.write = stream.read = stream.last_bytes = 0;
        stream.full = false;
        stream.target = 0;
        stream.client = stream.client_id = 0;
        stream.wanted = 0;
        stream.flags = static_cast<std::uint8_t>(stream.flags & ~reading);
        return 0;
    }
    return -1;
}

std::int32_t File3::seek(std::uint32_t at) {
    Stream* const stream = find(field(at, first_value));
    if (!stream) return bad_handle;
    const std::uint32_t offset = field(at, second_value), from = field(at, third_value);
    std::uint32_t target = stream->position;
    if (from == 0) target = offset;
    else if (from == 1) target += offset;
    // There is no seek from the end: any other number only reads the place.
    if (target != stream->position) stream->skip(static_cast<std::int32_t>(target - stream->position));
    stream->flags |= reading;
    return static_cast<std::int32_t>(stream->position);
}

std::int32_t File3::read(std::uint32_t at) {
    Stream* const stream = find(field(at, first_value));
    if (!stream) return bad_handle;
    if (stream->client != 0) return busy;
    stream->target = field(at, second_value);
    stream->wanted = static_cast<std::int32_t>(field(at, third_value) << 1) >> 1; // the original has 31 bits for it
    stream->to_second_processor = (field(at, fourth_value) & 1) != 0;
    stream->client = field(at, packet_client);
    stream->client_id = field(at, packet_client_id);
    return 0;
}

std::int32_t File3::file_number(std::uint32_t at) {
    const Stream* const stream = find(field(at, first_value));
    return stream ? stream->file : bad_handle;
}

// Answers 0 in any case; what is not there has the mode 0. Here files have the mode that directories have in a list,
// and the other way round.
std::int32_t File3::status(std::uint32_t at) {
    constexpr std::uint32_t path = 24;
    if (!(field(at, second_value) & in_archive)) stop("status outside of the archive: " + text(board_.memory(at + path,
        256), 0, 256));
    Status status;
    if (const std::int32_t file = find_file(at + path); file >= 0)
        status = {directory_mode, place(file).size};
    else if (find_directory(at + path).is_there())
        status = {file_mode, 0};
    answer_.result = 0;
    answer_.status_target = field(at, first_value);
    send(0, {}, &status);
    return 0;
}

// Sends one status for each entry, then the addresses of the names and the names. What mods have added comes behind the files of the archive, as
// long as there is room for it. The game goes through its list without a look at the result, so no mod may be the reason for a refusal.
std::int32_t File3::list_directory(std::uint32_t at) {
    const std::uint32_t target = field(at, first_value);
    const auto most = static_cast<std::int32_t>(field(at, second_value)), room = static_cast<std::int32_t>(field(at,
        third_value));
    if (room < smallest_list) return no_room;
    if (!(field(at, fourth_value) & in_archive))
        stop("list outside of the archive: " + text(board_.memory(at + packet_path, 256), 0, 256));
    const Directory asked = find_directory(at + packet_path);
    if (!asked.is_there()) return not_there;
    const std::int32_t directory = asked.in_archive;
    std::int32_t directories = 0, files = 0;
    if (directory >= 0) directories = index_->count_directories(directory), files = index_->count_files(directory);
    if (most < directories + files) return no_room;

    // The original does not look whether it got the memory.
    const std::uint32_t buffer = board_.heap().allocate(static_cast<std::uint32_t>(room));
    if (buffer == 0)
        stop("no memory for a list of " + std::to_string(room) + " bytes; the original writes to address 0");
    board_.heap().release(buffer); // only its size counts: the list is put together here

    std::vector<std::int32_t> places; // of the names
    std::string names;                // from the end of the buffer downwards, so the last one is in front
    std::int32_t last_directory = 0, last_file = 0;
    std::uint32_t to = target;
    const auto add = [&](const Status& status, const std::string& name) {
        Bytes entry(status_bytes);
        put(entry, status_mode, status.mode);
        put(entry, status_size, status.size);
        answer_.result = 0;
        answer_.done = 0;
        send(to, entry);
        to += status_bytes;
        names.insert(0, name + '\0');
        places.push_back(room - static_cast<std::int32_t>(names.size()));
    };
    while (directories + files > 0) {
        Status status;
        std::string name;
        if (directories > 0) {
            last_directory = index_->next_directory(directory, last_directory);
            status.mode = directory_mode;
            name = index_->directory_name(last_directory);
            --directories;
        } else {
            last_file = index_->next_file(directory, last_file);
            status = {file_mode, index_->place(last_file).size};
            name = index_->file_name(last_file);
            --files;
        }
        add(status, name);
        // The error still says "not done": the field keeps its value from the entries.
        if (places.back() < static_cast<std::int32_t>(places.size() * 4)) return no_room;
    }
    std::vector<std::string> left_out;
    for (const std::int32_t file : asked.added) {
        const auto added = board_.outside().added_file(file);
        if (!added) continue; // it is broken, and the game does without it
        const std::string name = file_name(file);
        const std::size_t bytes = names.size() + name.size() + 1 + (places.size() + 1) * 4;
        if (static_cast<std::int32_t>(places.size()) < most && bytes <= static_cast<std::size_t>(room))
            add({file_mode, added->size}, name);
        else
            left_out.push_back(name);
    }
    if (!left_out.empty()) {
        std::string note = "The game has room for " + std::to_string(most) + " names in its list of " + asked.path + ", and for " +
                           std::to_string(room) + " bytes with them. These files of mods are not in it: ";
        for (std::size_t i = 0; i < std::min(left_out.size(), named_in_a_note); ++i) note += (i ? ", " : "") + left_out[i];
        if (left_out.size() > named_in_a_note) note += " and " + std::to_string(left_out.size() - named_in_a_note) + " more";
        board_.outside().note(note);
    }
    Bytes table(places.size() * 4);
    const std::int32_t names_begin = room - static_cast<std::int32_t>(names.size());
    const std::uint32_t names_target = to + static_cast<std::uint32_t>(table.size());
    for (std::size_t i = 0; i < places.size(); ++i)
        put(table, i * 4, names_target + static_cast<std::uint32_t>(places[i] - names_begin));
    table.insert(table.end(), names.begin(), names.end());
    answer_.result = 0;
    answer_.done = 0;
    send(to, table);
    answer_.done = 1;
    return static_cast<std::int32_t>(places.size());
}

// Open, read and close in one.
std::int32_t File3::load(std::uint32_t at) {
    Stream* const stream = add_stream();
    if (!stream) return too_many_files;
    const std::uint8_t flags = static_cast<std::uint8_t>(field(at, fourth_value));
    if (!(flags & in_archive)) stop("load from outside of the archive: " + text(board_.memory(at + packet_path, 256),
        0, 256));
    const std::int32_t file = find_file(at + packet_path);
    if (file < 0) {
        remove_stream(*stream);
        return not_there;
    }
    const Stream place = *stream;
    *stream = {};
    stream->sectors = place.sectors;
    stream->id = place.id;
    stream->file = file;
    stream->flags = flags | reading | close_at_end;
    stream->target = field(at, first_value);
    stream->position = field(at, second_value);
    stream->wanted = static_cast<std::int32_t>(field(at, third_value) << 1) >> 1;
    stream->to_second_processor = !earlier_ && (field(at, fourth_value) >> 16 & 1) != 0; // FILE's load cannot do that
    stream->client = field(at, packet_client);
    stream->client_id = field(at, packet_client_id);
    return 0;
}

std::int32_t File3::pause(std::uint32_t at) {
    Stream* const stream = find(field(at, first_value));
    if (!stream) return bad_handle;
    if (field(at, second_value) != 0) stream->flags |= paused;
    else stream->flags = static_cast<std::uint8_t>(stream->flags & ~paused);
    return 0;
}

// ---- files of mods -------------------------------------------------------------------------------------------------

std::int32_t File3::find_file(std::uint32_t path) const {
    if (const auto added = board_.outside().added_file(index_->path(path))) return added->handle;
    return index_->find_file(path);
}

ArchiveIndex::Place File3::place(std::int32_t file) const {
    if (file < ae3::Outside::first_added_handle) return index_->place(file);
    const auto added = board_.outside().added_file(file);
    if (!added) stop("a file of a mod is not there any more");
    // read_file() counts from the begin of the archive. A file in front of it would come out right as well: both numbers go round at the same place.
    return {added->sector - registers_[archive_sector], added->size};
}

std::string File3::file_name(std::int32_t file) const {
    if (file < ae3::Outside::first_added_handle) return index_->file_name(file);
    const std::string_view path = board_.outside().added_name(file);
    return std::string(path.substr(path.rfind('/') + 1));
}

// The index is content with the first letters of a name: "stage/castle" finds "stage/castle_a". Whoever asks for a directory that a mod has with
// just this name means that one.
File3::Directory File3::find_directory(std::uint32_t path) const {
    std::string name = index_->path(path);
    if (name.ends_with('/')) name.pop_back();
    const std::int32_t found = index_->find_directory(path);
    std::string whole = found >= 0 ? index_->directory_path(found, 1 + static_cast<std::size_t>(std::ranges::count(name, '/'))) : name;
    if (whole != name)
        if (const auto added = board_.outside().added_in(name); !added.empty()) return {ArchiveIndex::not_found, name, added};
    const auto added = board_.outside().added_in(whole);
    return {found, std::move(whole), added};
}

} // namespace services
