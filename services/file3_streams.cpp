// FILE3's streams: how they share the buffer, how the drive fills it and how the data gets to the game.
#include "file3.h"

#include "timing.h"

#include <algorithm>
#include <bit>
#include <span>

namespace services {
namespace {

constexpr std::uint32_t sector_mask = 1023; // the original counts sectors with 10 bits
constexpr std::uint32_t in_sector = 2047;

[[noreturn]] void stop(const std::string& what) { throw std::runtime_error("FILE3: " + what); }

} // namespace

// ---- one stream ----------------------------------------------------------------------------------------------------

std::uint32_t File3::Stream::filled() const {
    if (full) return sectors;
    return write < read ? (sectors - (read - write)) & sector_mask : (write - read) & sector_mask;
}

std::int32_t File3::Stream::bytes_ready() const {
    const std::uint32_t missing = (0u - last_bytes) & in_sector; // of the last sector
    return static_cast<std::int32_t>(filled() * sector_bytes - (position & in_sector) - missing);
}

// What is in the buffer up to the new place is dropped. A place outside of the buffer empties it. The original does not
// see whether the drive has already been there: a place in this stream's part but not read yet counts as read.
void File3::Stream::skip(std::int32_t bytes) {
    const std::int32_t in_buffer = static_cast<std::int32_t>(position & in_sector) + bytes;
    const std::int32_t step = (in_buffer < 0 ? in_buffer + static_cast<std::int32_t>(in_sector) : in_buffer) >> 11;
    position += static_cast<std::uint32_t>(bytes);
    if (step != 0) full = false;
    read = (read + static_cast<std::uint32_t>(step)) & sector_mask;
    if (read < sectors) return;
    read = (read - sectors) & sector_mask;
    if (read < sectors) return;
    write = read = last_bytes = 0;
}

void File3::Stream::consume(std::int32_t bytes) {
    const std::uint32_t step = ((position & in_sector) + static_cast<std::uint32_t>(bytes)) / sector_bytes;
    target += static_cast<std::uint32_t>(bytes);
    wanted -= bytes;
    position += static_cast<std::uint32_t>(bytes);
    if (step != 0) full = false;
    read = (read + step) & sector_mask;
    if (read >= sectors) read = (read - sectors) & sector_mask;
}

void File3::Stream::accept(std::int32_t bytes) {
    const std::int32_t step = (bytes + static_cast<std::int32_t>(in_sector)) / sector_bytes;
    write = (write + static_cast<std::uint32_t>(step)) & sector_mask;
    if (write >= sectors) write = 0;
    if (step != 0 && write == read) full = true;
    last_bytes = static_cast<std::uint32_t>(bytes) & in_sector;
}

// ---- sharing the buffer --------------------------------------------------------------------------------------------

// The first stream gets the whole buffer. Each new one takes half of the largest part, and that one goes on with what
// it had read ahead in the other half. If its data lies in both halves, what is in the wrong one is read again.
File3::Stream* File3::add_stream() {
    if (count_ >= most_streams) return nullptr;
    const auto id = static_cast<std::uint8_t>(std::countr_one(used_ids_));
    used_ids_ |= 1u << id;
    if (count_ == 0) {
        streams_[0].sectors = static_cast<std::uint16_t>(registers_[buffer_sectors]);
        streams_[0].id = id;
        count_ = 1;
        return &streams_[0];
    }
    const auto used = std::span(streams_).first(count_);
    const auto largest = static_cast<std::size_t>(std::ranges::max_element(used, {}, &Stream::sectors) - used.begin());
    std::move_backward(streams_.begin() + static_cast<std::ptrdiff_t>(largest),
        streams_.begin() + static_cast<std::ptrdiff_t>(count_),
                       streams_.begin() + static_cast<std::ptrdiff_t>(count_) + 1);
    ++count_;
    Stream& front = streams_[largest];
    Stream& back = streams_[largest + 1]; // both are the old stream for now
    const std::uint16_t whole = front.sectors, half = whole / 2;

    if (front.read < half) { // the old stream keeps the front
        front.sectors = half;
        if (front.write >= half || front.read >= front.write) {
            if (front.write != front.read || front.full) {
                front.full = front.write != front.read && front.read == 0;
                front.write = 0;
            }
            front.flags |= reading;
        }
        back = {};
        back.sectors = static_cast<std::uint16_t>(whole - half);
        back.id = id;
        return &back;
    }
    back.sectors = static_cast<std::uint16_t>(whole - half);
    if (back.write < back.read || back.full) {
        back.write = 0;
        back.full = false;
    } else {
        back.write = (back.write - half) & sector_mask;
    }
    back.read = (back.read - half) & sector_mask;
    back.flags |= reading;
    front = {};
    front.sectors = half;
    front.id = id;
    return &front;
}

// The stream before it gets its part, or the one behind it if it is the first.
void File3::remove_stream(Stream& stream) {
    const auto place = static_cast<std::size_t>(&stream - streams_.data());
    if (place >= count_) return;
    used_ids_ &= ~(1u << stream.id);
    if (count_ >= 2) {
        const std::uint16_t part = stream.sectors;
        if (place == 0) {
            Stream& next = streams_[1]; // its data now begins further back
            next.write = next.write < next.read || next.full ? 0 : (next.write + part) & sector_mask;
            next.full = false;
            next.read = (next.read + part) & sector_mask;
            next.sectors = static_cast<std::uint16_t>(next.sectors + part);
            next.flags |= reading;
        } else {
            Stream& previous = streams_[place - 1];
            if (previous.write < previous.read || previous.full) {
                previous.write = previous.sectors & sector_mask;
                previous.full = false;
            }
            previous.sectors = static_cast<std::uint16_t>(previous.sectors + part);
            previous.flags |= reading;
        }
        std::move(streams_.begin() + static_cast<std::ptrdiff_t>(place) + 1,
            streams_.begin() + static_cast<std::ptrdiff_t>(count_),
                  streams_.begin() + static_cast<std::ptrdiff_t>(place));
    }
    --count_;
}

File3::Stream* File3::find(std::uint32_t id) {
    const auto used = std::span(streams_).first(count_);
    const auto found = std::ranges::find(used, static_cast<std::uint8_t>(id), &Stream::id);
    return found == used.end() ? nullptr : &*found;
}

// ---- the work ------------------------------------------------------------------------------------------------------

bool File3::has_work() const {
    return std::ranges::any_of(std::span(streams_).first(count_), [](const Stream& stream) {
        return stream.client != 0 || (stream.has(reading) && !stream.has(paused) && stream.filled() < stream.sectors);
    });
}

// Fills every stream as far as there is room, one after the other; then gives each waiting request what is there.
Task<bool> File3::serve_streams() {
    if (count_ == 0) co_return false;
    bool worked = false;
    answer_.size = 32;
    answer_.request = 7; // also if the request was a load
    answer_.ring_free_up_to = ring_read_;

    std::uint32_t part = 0; // where the stream's part of the buffer begins
    for (std::size_t i = 0; i < count_; ++i) {
        Stream& stream = streams_[i];
        const std::uint32_t filled = stream.filled(), free = stream.sectors - filled;
        answer_.client = stream.client;
        answer_.client_id = stream.client_id;
        answer_.done = 0;
        if (stream.has(reading) && !stream.has(paused) && free != 0) {
            worked = true;
            const std::uint32_t offset = (stream.position & ~in_sector) + filled * sector_bytes;
            const std::int32_t result = co_await fill_pieces(stream, part, static_cast<std::int32_t>(free), offset);
            if (result < 0 && stream.client != 0) {
                answer_.done = 1;
                answer(result);
                stream.client = 0;
            }
        }
        part += stream.sectors;
    }

    part = 0;
    for (std::size_t i = 0; i < count_;) {
        Stream& stream = streams_[i];
        const std::int32_t ready = stream.bytes_ready();
        answer_.client = stream.client;
        answer_.client_id = stream.client_id;
        answer_.done = 0;
        if (stream.client != 0) {
            if (ready == 0 && !stream.has(reading)) { // behind the end of the file
                answer_.done = 1;
                answer(0);
                worked = true;
            } else if (ready != 0) {
                deliver(stream, part, ready);
                worked = true;
            }
        }
        if (answer_.done != 0) {
            stream.client = 0;
            if (stream.has(close_at_end)) {
                remove_stream(stream);
                i = 0; // the parts have changed
                part = 0;
                continue;
            }
        }
        part += stream.sectors;
        ++i;
    }
    co_return worked;
}

// ---- from the drive into the buffer --------------------------------------------------------------------------------

// A stream can have a list of signed bytes: read so many sectors, skip so many (below zero), -128 is the end. The list
// lies in the second processor's memory and is used up: what has been read is taken off its numbers.
Task<std::int32_t> File3::fill_pieces(Stream& stream, std::uint32_t part, std::int32_t sectors, std::uint32_t offset) {
    constexpr std::int8_t end_of_list = -128;
    std::uint32_t at = stream.end != 0 ? 0 : stream.pieces;
    if (at == 0) co_return co_await fill(stream, part, sectors, offset);

    std::int32_t total = 0;
    while (sectors != 0) {
        const auto piece = static_cast<std::int8_t>(board_.memory(at, 1)[0]);
        if (piece == end_of_list) {
            stream.flags = static_cast<std::uint8_t>(stream.flags & ~reading);
            break;
        }
        if (piece <= 0) {
            stream.pieces_position -= static_cast<std::uint32_t>(piece * sector_bytes);
            ++at;
            continue;
        }
        const std::int32_t now = std::min<std::int32_t>(sectors, piece);
        board_.memory(at, 1)[0] = static_cast<std::uint8_t>(piece - now);
        const std::int32_t got = co_await fill(stream, part, now, stream.pieces_position);
        if (got < 0) {
            total = got;
            break;
        }
        total += got;
        sectors -= got;
        stream.pieces_position += static_cast<std::uint32_t>(got * sector_bytes);
    }
    stream.pieces = at;
    co_return total;
}

// Reads up to the end of the stream's part and goes on at its begin. Gives the sectors.
Task<std::int32_t> File3::fill(Stream& stream, std::uint32_t part, std::int32_t sectors, std::uint32_t offset) {
    const std::uint32_t begin = buffer_ + part * sector_bytes;
    const std::int32_t up_to_end = static_cast<std::int32_t>(stream.sectors) - static_cast<std::int32_t>(stream.write);
    const ArchiveIndex::Place file = index_->place(stream.file);
    const auto choose = board_.timing().quick_file;
    const bool quick = choose && choose(index_->file_name(stream.file));

    const std::int32_t asked = std::min(sectors, up_to_end) * sector_bytes;
    std::int32_t got = co_await read_file(begin + stream.write * sector_bytes, file, offset, asked, quick);
    offset += static_cast<std::uint32_t>(got);
    if (stream.end != 0 && static_cast<std::int32_t>(stream.end) < static_cast<std::int32_t>(offset)) {
        got -= static_cast<std::int32_t>(offset - stream.end);
        offset = stream.end;
    }
    stream.accept(got);
    if (got < asked) {
        stream.flags = static_cast<std::uint8_t>(stream.flags & ~reading);
        co_return (got + static_cast<std::int32_t>(in_sector)) / sector_bytes;
    }
    if (up_to_end < sectors) {
        // The original does not look at the stream's end here.
        const std::int32_t rest = (sectors - up_to_end) * sector_bytes;
        const std::int32_t more = co_await read_file(begin, file, offset, rest, quick);
        stream.accept(more);
        if (more < rest) stream.flags = static_cast<std::uint8_t>(stream.flags & ~reading);
        got += more;
    }
    co_return (got + static_cast<std::int32_t>(in_sector)) / sector_bytes;
}

// The original asks for its read and, if it is refused, sleeps 10 ms (FILE: 16 ms) and asks again. Here the thread sleeps until
// something changes and then looks when the original would.
Task<void> File3::wait_for_drive() {
    const std::uint64_t pause = board_.timing().like_the_console ? (earlier_ ? 16 : 10) * millisecond : 1, begin = board_.now();
    while (!drive_.ready_to_read()) {
        drive_.when_changed(waker());
        co_await Sleep{*this};
        const std::uint64_t looks = std::max<std::uint64_t>(1, (board_.now() - begin + pause - 1) / pause);
        wake_at(begin + looks * pause);
        co_await Sleep{*this};
    }
}

// Whole sectors come from the disc; the result says how much of them belongs to the file.
Task<std::int32_t> File3::read_file(std::uint32_t to, ArchiveIndex::Place file, std::uint32_t offset,
    std::int32_t bytes, bool quick) {
    const std::int32_t before = static_cast<std::int32_t>(offset) / sector_bytes;
    const std::uint32_t in_file = (file.size + in_sector) / sector_bytes;
    std::int32_t sectors = bytes / sector_bytes;
    if (in_file < static_cast<std::uint32_t>(before + sectors)) sectors = static_cast<std::int32_t>(in_file) - before;
    if (sectors == 0) co_return 0;
    if (sectors < 0 || before < 0)
        stop("read outside of a file; the original asks the drive for a negative number of sectors");

    const std::uint32_t first = registers_[archive_sector] + file.first_sector + static_cast<std::uint32_t>(before);
    const auto count = static_cast<std::uint32_t>(sectors);
    const auto memory = board_.memory(to, count * sector_size);
    for (;;) {
        co_await wait_for_drive();
        bool good = false;
        // All at once: nobody sees the blocks. `good` lies in this function's frame, which goes when the object does.
        const std::weak_ptr<int> alive = alive_;
        drive_.read({first, count, count, count, quick},
                    [alive, memory](std::uint32_t, View data) {
                        if (!alive.expired()) std::ranges::copy(data, memory.begin());
                    },
                    [this, alive, &good](bool worked) {
                        if (alive.expired()) return;
                        good = worked;
                        wake();
                    });
        co_await Sleep{*this};
        if (good) break;
        // The original tries again for ever. The pause is for a program without a disc: it would stand still.
        wake_at(board_.now() + 10 * millisecond);
        co_await Sleep{*this};
    }
    co_return file.size < offset + static_cast<std::uint32_t>(bytes)
        ? static_cast<std::int32_t>(file.size - offset) : bytes;
}

// ---- from the buffer to the game -----------------------------------------------------------------------------------

void File3::deliver_piece(const Stream& stream, std::uint32_t from, std::uint32_t target, std::uint32_t bytes) {
    const auto data = board_.memory(from, bytes);
    if (stream.to_second_processor) {
        if (bytes) std::memmove(board_.memory(target, bytes).data(), data.data(), bytes);
        send();
    } else {
        send(target, data);
    }
}

// Sends what is there and wanted, in two pieces if it goes over the end of the stream's part. The last piece is filled
// up to 16 bytes with what follows in the buffer, as the bus moves nothing smaller.
void File3::deliver(Stream& stream, std::uint32_t part, std::int32_t ready) {
    const std::uint32_t begin = buffer_ + part * sector_bytes, end = begin + stream.sectors * sector_bytes;
    const std::uint32_t from = begin + stream.read * sector_bytes + (stream.position & in_sector);
    const std::int32_t bytes = std::min(stream.wanted, ready);
    if (bytes < 0)
        stop("a read of a negative size or behind the end of the file; the original sends whatever lies in memory");
    const auto filled_up = [](std::uint32_t size) { return (size + 15) & ~15u; };
    const bool all = bytes >= stream.wanted;

    const std::uint32_t up_to_end = end - from;
    if (static_cast<std::uint32_t>(bytes) > up_to_end) {
        answer_.result = static_cast<std::int32_t>(up_to_end);
        answer_.done = 0;
        deliver_piece(stream, from, stream.target, up_to_end);
        answer_.result = bytes - static_cast<std::int32_t>(up_to_end);
        answer_.done = all;
        deliver_piece(stream, begin, stream.target + up_to_end, filled_up(static_cast<std::uint32_t>(answer_.result)));
    } else {
        answer_.result = bytes;
        answer_.done = all;
        deliver_piece(stream, from, stream.target, filled_up(static_cast<std::uint32_t>(bytes)));
    }
    stream.consume(bytes);
}

} // namespace services
