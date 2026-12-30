#include "list.h"

#include "bytes.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <type_traits>

#include <smmintrin.h>

namespace renderer {
namespace {

[[noreturn]] void fail(const char* what, std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, " 0x%08x", value);
    throw std::runtime_error(std::string("drawing list: ") + what + text);
}

// Reads as DMA does. Bit 31 of an address selects the scratchpad; the game also writes its CPU address.
struct Source {
    std::span<const std::uint8_t> memory, scratchpad;
    ListData& to;
    List::Allowed allowed = nullptr;
    std::vector<List::Place>* places = nullptr;

    static bool in_scratchpad(std::uint32_t address) {
        return (address & 0x80000000u) || (address & 0xF0000000u) == 0x70000000u;
    }
    // Twice the main memory. No list is that long; without a limit a chain in a circle would fill all memory of the PC.
    static constexpr std::size_t longest = 64u << 20;

    void reads(std::uint32_t address, std::size_t at, std::size_t size) const {
        const List::Place place{in_scratchpad(address), static_cast<std::uint32_t>(at), size};
        if (allowed && !allowed(place)) fail("reads where no memory is, at", address);
        if (places) places->push_back(place);
        to.bytes += size;
    }
    void append(std::uint32_t address, std::size_t size) const {
        if (size > longest - to.stream.size()) fail("longer than 64 MB, at", address);
        if (!size) return;
        const auto from = in_scratchpad(address) ? scratchpad : memory;
        std::size_t at = address & (from.size() - 1);
        reads(address, at, size);
        auto* out = to.stream.room(size);
        to.stream.take(size);
        while (size) { // both memories wrap around
            const auto part = std::min(size, from.size() - at);
            std::memcpy(out, from.data() + at, part);
            out += part, size -= part;
            at = 0;
        }
    }
    std::uint64_t tag(std::uint32_t address) const {
        const auto from = in_scratchpad(address) ? scratchpad : memory;
        const auto at = address & (from.size() - 1) & ~15u;
        reads(address, at, 16);
        return load<std::uint64_t>(from.data() + at);
    }
};

// One element of an unpack: up to four components of 32, 16 or 8 bits, or one 5:5:5:1 colour.
struct Elements {
    unsigned components, bytes; // bytes of one component
    bool colour, zero_extend;

    explicit Elements(std::uint32_t code)
        : components(((code >> 26) & 3) + 1), bytes(4u >> ((code >> 24) & 3)),
          colour(((code >> 24) & 15) == 15), zero_extend(code & 0x4000) {
        if (((code >> 24) & 3) == 3 && !colour) fail("unknown unpack format", code);
    }
    unsigned size() const { return colour ? 2 : components * bytes; }

    std::uint32_t component(const std::uint8_t* from) const {
        switch (bytes) {
        case 4: return load<std::uint32_t>(from);
        case 2: return zero_extend ? load<std::uint16_t>(from) : static_cast<std::uint32_t>(load<std::int16_t>(from));
        default: return zero_extend ? *from : static_cast<std::uint32_t>(static_cast<std::int8_t>(*from));
        }
    }

    // Writes all four fields: one component goes to all, two are repeated, and the fourth of three is whatever follows
    // in the list. At the very end of the list `lanes` keeps it.
    void read(const std::uint8_t* from, const std::uint8_t* end, std::array<std::uint32_t, 4>& lanes) const {
        if (colour) {
            const std::uint32_t c = load<std::uint16_t>(from);
            lanes = {(c & 0x1F) << 3, (c >> 5 & 0x1F) << 3, (c >> 10 & 0x1F) << 3, (c >> 15) << 7};
            return;
        }
        for (unsigned i = 0; i < 4; ++i) {
            const auto* at = from + (components == 3 ? i : i % components) * bytes; // at most the end itself
            if (end - at >= static_cast<std::ptrdiff_t>(bytes)) lanes[i] = component(at);
        }
    }
};

// What a list has begun must not get into the next one when it ends with an exception.
struct DropAfterError {
    Packets& packets;
    int before = std::uncaught_exceptions();
    ~DropAfterError() {
        if (std::uncaught_exceptions() > before) packets.drop();
    }
};

// What becomes of the lanes of one quadword: which come from the list, which keep their old value, and the values of the others, which
// come from the row and column registers.
struct Merge {
    __m128i input, old, fixed;
};
// `selects`: the two bits for each lane. 0: from the list, 1: row, 2: column, 3: write protected. `filled`: nothing comes from the list, and
// the row registers take its place.
Merge merge_of(std::uint32_t selects, bool filled, __m128i row, std::uint32_t column) {
    const auto select = _mm_and_si128(_mm_set1_epi32(static_cast<int>(selects)), _mm_setr_epi32(3, 3 << 2, 3 << 4, 3 << 6));
    const auto is = [&](int which) { return _mm_cmpeq_epi32(select, _mm_setr_epi32(which, which << 2, which << 4, which << 6)); };
    auto from_row = is(1), input = is(0);
    if (filled) from_row = _mm_or_si128(from_row, input), input = _mm_setzero_si128();
    return {input, is(3), _mm_or_si128(_mm_and_si128(from_row, row), _mm_and_si128(is(2), _mm_set1_epi32(static_cast<int>(column))))};
}

// One element of the list as four lanes. One component goes to all, two are repeated, and the fourth of three is whatever follows.
template <class Component, unsigned components>
__m128i lanes_of(const std::uint8_t* from) {
    if constexpr (sizeof(Component) == 4) {
        if constexpr (components == 1) return _mm_set1_epi32(load<int>(from));
        else if constexpr (components == 2) return _mm_shuffle_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(from)), 0x44);
        else return _mm_loadu_si128(reinterpret_cast<const __m128i*>(from));
    } else {
        __m128i raw;
        if constexpr (sizeof(Component) * components <= 1) raw = _mm_cvtsi32_si128(*from);
        else if constexpr (sizeof(Component) * components == 2) raw = _mm_cvtsi32_si128(load<std::uint16_t>(from));
        else if constexpr (sizeof(Component) * components <= 4) raw = _mm_cvtsi32_si128(load<int>(from));
        else raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(from));
        const auto wide = std::is_same_v<Component, std::uint16_t>  ? _mm_cvtepu16_epi32(raw)
                          : std::is_same_v<Component, std::int16_t> ? _mm_cvtepi16_epi32(raw)
                          : std::is_same_v<Component, std::uint8_t> ? _mm_cvtepu8_epi32(raw)
                                                                    : _mm_cvtepi8_epi32(raw);
        return components == 1 ? _mm_shuffle_epi32(wide, 0) : components == 2 ? _mm_shuffle_epi32(wide, 0x44) : wide;
    }
}

struct Unpack {
    std::uint8_t* data; // VU1's memory
    unsigned at, count, write, cycle, stride;
    bool masked;
    std::uint32_t mask;
    const std::array<std::uint32_t, 4>&row, &column;

    __m128i* target(unsigned place) const { return reinterpret_cast<__m128i*>(data + std::size_t{place % 1024} * 16); }
    Merge merge(unsigned line, bool filled) const {
        return merge_of(masked ? mask >> line * 8 & 0xFF : 0, filled, _mm_loadu_si128(reinterpret_cast<const __m128i*>(row.data())), column[line]);
    }
};
__m128i merged(const Merge& m, __m128i input, __m128i old) {
    return _mm_or_si128(m.fixed, _mm_or_si128(_mm_and_si128(input, m.input), _mm_and_si128(old, m.old)));
}

// Only from the registers: the list gives nothing.
void fill(const Unpack& u) {
    if (!u.masked || !(u.mask & 0xAAAAAAAAu)) { // no lane from a column register and none that is protected
        const auto row = _mm_loadu_si128(reinterpret_cast<const __m128i*>(u.row.data()));
        for (unsigned i = 0; i < u.count; ++i) _mm_store_si128(u.target(u.at + i), row);
        return;
    }
    Merge lines[4];
    for (unsigned line = 0; line < std::min({u.write, u.count, 4u}); ++line) lines[line] = u.merge(line, true);
    for (unsigned i = 0, in_cycle = 0; i < u.count; ++i) {
        auto* const target = u.target(u.at + i); // the stride is the length then
        const auto& m = lines[std::min(in_cycle, 3u)];
        _mm_store_si128(target, _mm_or_si128(m.fixed, _mm_and_si128(_mm_load_si128(target), m.old)));
        if (++in_cycle == u.write) in_cycle = 0;
    }
}

// Unpacks elements of one format until the list has less than four components left, and says how many it did.
template <class Component, unsigned components>
unsigned unpack_fast(const Unpack& u, const std::uint8_t*& from, const std::uint8_t* end) {
    constexpr std::size_t size = components * sizeof(Component), read = 4 * sizeof(Component);
    if (static_cast<std::size_t>(end - from) < read) return 0;
    const auto whole = (static_cast<std::size_t>(end - from) - read) / size + 1; // elements with four components to read
    if (u.write == 1) { // nearly all
        const auto count = static_cast<unsigned>(std::min<std::size_t>(u.count, whole));
        if (!u.masked) {
            for (unsigned i = 0, at = u.at; i < count; ++i, at += u.stride, from += size) _mm_store_si128(u.target(at), lanes_of<Component, components>(from));
        } else {
            const auto m = u.merge(0, false);
            for (unsigned i = 0, at = u.at; i < count; ++i, at += u.stride, from += size)
                _mm_store_si128(u.target(at), merged(m, lanes_of<Component, components>(from), _mm_load_si128(u.target(at))));
        }
        return count;
    }
    Merge merges[2][4]; // [nothing from the list][line of the mask]
    for (unsigned filled = 0; filled < 2; ++filled)
        for (unsigned line = 0; line < 4; ++line) merges[filled][line] = u.merge(line, filled);
    auto at = u.at, in_cycle = 0u;
    for (unsigned i = 0; i < u.count; ++i) {
        const bool filled = in_cycle >= u.cycle;
        auto input = _mm_setzero_si128();
        if (!filled) {
            if (static_cast<std::size_t>(end - from) < read) return i;
            input = lanes_of<Component, components>(from), from += size;
        }
        _mm_store_si128(u.target(at), merged(merges[filled][std::min(in_cycle, 3u)], input, _mm_load_si128(u.target(at))));
        ++at;
        if (++in_cycle == u.write) in_cycle = 0, at += u.stride - u.write;
    }
    return u.count;
}
template <class Component>
unsigned unpack_fast(unsigned components, const Unpack& u, const std::uint8_t*& from, const std::uint8_t* end) {
    switch (components) {
    case 1: return unpack_fast<Component, 1>(u, from, end);
    case 2: return unpack_fast<Component, 2>(u, from, end);
    case 3: return unpack_fast<Component, 3>(u, from, end);
    default: return unpack_fast<Component, 4>(u, from, end);
    }
}
unsigned unpack_fast(const Elements& e, const Unpack& u, const std::uint8_t*& from, const std::uint8_t* end) {
    if (e.bytes == 4) return unpack_fast<std::uint32_t>(e.components, u, from, end);
    if (e.bytes == 2 && e.zero_extend) return unpack_fast<std::uint16_t>(e.components, u, from, end);
    if (e.bytes == 2) return unpack_fast<std::int16_t>(e.components, u, from, end);
    if (e.zero_extend) return unpack_fast<std::uint8_t>(e.components, u, from, end);
    return unpack_fast<std::int8_t>(e.components, u, from, end);
}

// Of each `write` quadwords the first `cycle` come from the list. If cycle is larger, the rest is skipped in VU1's
// memory instead. A length of 0 counts as 1, unless it is the cycle of a pure fill.
struct Lengths {
    unsigned count, write, cycle;
    std::size_t size; // of the data in the list, in bytes

    Lengths(std::uint32_t code, std::uint8_t cycle_length, std::uint8_t write_length, const Elements& elements)
        : count((code >> 16 & 0xFF) ? (code >> 16 & 0xFF) : 256), write(write_length ? write_length : 1),
          cycle(!cycle_length && !write_length ? 1 : cycle_length) {
        const unsigned from_list = cycle >= write ? count : cycle ? count / write * cycle + std::min(count % write, cycle) : 0;
        size = (std::size_t{from_list} * elements.size() + 3) & ~std::size_t{3};
    }
};

// By the processor: a command that asks for an interrupt, or a MARK.
bool is_noticed(std::uint32_t code) { return code & 0x80000000u || (code >> 24 & 0x7F) == 0x07; }

std::span<const std::uint8_t> payload(std::span<const std::uint8_t> stream, std::size_t position, std::size_t size) {
    if (size > stream.size() - position) throw std::runtime_error("drawing list: ends inside a command");
    return stream.subspan(position, size);
}

template<bool noting = false> void collect_all(const Kick& kick, const Source& source) {
    source.to.stream.clear();
    source.to.notes.reset();
    source.to.scenery.clear();
    source.to.bytes = 0;
    const auto mode = kick.chcr >> 2 & 3;
    if (!(kick.chcr & 1) || mode > 1) fail("not a transfer from memory, CHCR", kick.chcr);
    source.append(kick.madr, std::size_t{kick.qwc} * 16);
    if (mode == 0) return;

    std::uint32_t stack[2]{kick.asr0, kick.asr1};
    bool extra_call[3]{};
    unsigned depth = kick.chcr >> 4 & 3;
    if (depth > 2) fail("more callers than the channel keeps, CHCR", kick.chcr);
    std::uint32_t at = kick.tadr;
    // The limit only stops a chain that runs in a circle. A picture with much text has several thousand tags.
    for (unsigned tags = 0; tags < 1u << 20; ++tags) {
        const auto before = source.to.bytes;
        bool extra = false;
        if constexpr (noting)
            extra = extra_call[depth] || (List::extra_packet && !Source::in_scratchpad(at) &&
                List::extra_packet(static_cast<std::uint32_t>(at & (source.memory.size() - 1))));
        const auto tag = source.tag(at);
        const auto size = bits(tag, 0, 16) * 16;
        const auto address = static_cast<std::uint32_t>(tag >> 32);
        const auto after = at + 16;
        auto data = after;
        bool last = (tag & 0x80000000u) && (kick.chcr & 0x80);
        // The two words behind the tag are commands as well. The channel sends them ahead of the block.
        if (kick.chcr & 0x40) source.append(at + 8, 8);
        switch (bits(tag, 28, 3)) {
        case 0: data = address; last = true; break;         // refe: the last block, elsewhere
        case 1: at = after + size; break;                   // cnt: go on behind the block
        case 2: at = address; break;                        // next
        case 3: case 4: data = address; at = after; break;  // ref, refs: a block elsewhere
        case 5:                                             // call
            if (depth > 1) fail("call too deep at", at);
            stack[depth++] = after + size;
            if constexpr (noting) extra_call[depth] = extra;
            at = address;
            break;
        case 6:                                             // ret: ends the list if there is no caller
            if (depth) at = stack[--depth];
            else last = true;
            break;
        case 7: last = true; break;                         // end
        }
        source.append(data, size);
        if constexpr (noting) {
            if (extra) source.to.bytes = before;
            if (List::note && size && !Source::in_scratchpad(data))
                List::note(source.to, static_cast<std::uint32_t>(data & (source.memory.size() - 1)), size);
            if (List::returned && bits(tag, 28, 3) == 6 && !last && !Source::in_scratchpad(at))
                List::returned(source.to, static_cast<std::uint32_t>(at & (source.memory.size() - 1)));
        }
        if (last) return;
    }
    fail("the chain does not end, tag at", at);
}

Kick without_commands(Kick kick) {
    kick.chcr &= ~0x40u; // channel 2 never sends the words behind a tag
    return kick;
}

} // namespace

thread_local List::Note List::note = nullptr;
thread_local List::Returned List::returned = nullptr;
thread_local bool (*List::extra_packet)(std::uint32_t) = nullptr;

void List::collect(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad, ListData& to,
                   Allowed allowed) {
    if ((note || returned || extra_packet) && (kick.chcr & 0x40)) return collect_all<true>(kick, {memory, scratchpad, to, allowed});
    collect_all(kick, {memory, scratchpad, to, allowed});
}
void List::collect_packets(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad, ListData& to,
                           Allowed allowed) {
    collect_all(without_commands(kick), {memory, scratchpad, to, allowed});
}

std::vector<List::Place> List::places(const Kick& kick, std::span<const std::uint8_t> memory,
                                      std::span<const std::uint8_t> scratchpad) {
    std::vector<Place> places;
    places.reserve(8192);
    ListData data;
    collect_all(kick, {memory, scratchpad, data, nullptr, &places});
    return places;
}

std::vector<std::uint32_t> List::run(const Kick& kick, std::span<const std::uint8_t> memory,
                                     std::span<const std::uint8_t> scratchpad, Vu1& vu1, Packets& packets) {
    const DropAfterError drop{packets};
    collect(kick, memory, scratchpad, own_);
    return run(own_, vu1, packets);
}

std::vector<std::uint32_t> List::run(const ListData& data, Vu1& vu1, Packets& packets) {
    const DropAfterError drop{packets};
    if (data.notes) data.notes->begin(*this, data, vu1, packets);
    const std::span<const std::uint8_t> stream = data.stream;
    std::vector<std::uint32_t> noticed;
    std::size_t position = 0;
    const auto run_to = [&](std::size_t end) {
        while (position + 4 <= end) {
            const auto code = load<std::uint32_t>(stream.data() + position);
            position = command(code, position + 4, stream, vu1, packets);
            if (is_noticed(code)) noticed.push_back(code);
        }
    };
    for (const auto& extra : data.scenery) {
        if (extra->offset > stream.size()) break;
        run_to(extra->offset);
        if (position == extra->offset) extra->draw(*this, vu1, packets);
    }
    run_to(stream.size());
    packets.finish();
    if (data.notes) data.notes->end();
    return noticed;
}

void List::run_packets(const Kick& kick, std::span<const std::uint8_t> memory, std::span<const std::uint8_t> scratchpad,
                       Packets& packets) {
    const DropAfterError drop{packets};
    collect_packets(kick, memory, scratchpad, own_);
    run_packets(own_, packets);
}

void List::run_packets(const ListData& data, Packets& packets) {
    const DropAfterError drop{packets};
    packets.feed(Path::list, data.stream);
    packets.finish();
}

// ---- Looking ahead: the commands with their sizes and nothing of what they do

LookAhead::Found LookAhead::list(const ListData& data) {
    const std::span<const std::uint8_t> stream = data.stream;
    Found found;
    std::size_t position = 0;
    while (position + 4 <= stream.size()) {
        const auto code = load<std::uint32_t>(stream.data() + position);
        const auto immediate = static_cast<std::uint16_t>(code);
        const auto number = code >> 16 & 0xFF, operation = code >> 24 & 0x7F;
        position += 4;
        std::size_t size = 0;
        if (operation >= 0x60) size = Lengths(code, cycle_length, write_length, Elements(code)).size;
        else switch (operation) {
        case 0x01: cycle_length = static_cast<std::uint8_t>(immediate), write_length = static_cast<std::uint8_t>(immediate >> 8); break;
        case 0x00: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x10: case 0x11: case 0x13: case 0x14: case 0x15: case 0x17: break;
        case 0x20: size = 4; break;
        case 0x30: case 0x31: size = 16; break;
        case 0x4A: size = (number ? number : 256u) * 8; break;
        case 0x50: case 0x51:
            size = (immediate ? immediate : 0x10000u) * 16;
            feed(payload(stream, position, size), found);
            break;
        default: fail("unknown command", code);
        }
        position += payload(stream, position, size).size();
        if (is_noticed(code)) found.noticed.push_back(code);
    }
    return found;
}

LookAhead::Found LookAhead::packets(std::span<const std::uint8_t> data) {
    Found found;
    feed(data, found);
    return found;
}

// As Packets::feed counts. Only a packed quadword with a register of any number (name 14) can hold a message.
void LookAhead::feed(std::span<const std::uint8_t> data, Found& found) {
    const auto* at = data.data();
    const auto* const end = at + data.size() / 16 * 16;
    auto& t = tag_;
    while (at < end) {
        if (!t.left) {
            const auto low = load<std::uint64_t>(at);
            t.names = load<std::uint64_t>(at + 8);
            t.format = static_cast<std::uint8_t>(bits(low, 58, 2));
            t.name_count = static_cast<std::uint8_t>(bits(low, 60, 4) ? bits(low, 60, 4) : 16);
            t.next = 0;
            t.left = bits(low, 0, 15) * (t.format < 2 ? t.name_count : 1u);
            at += 16;
            continue;
        }
        const unsigned in_quadword = t.format == 1 ? 2 : 1;
        const auto quadwords = std::min<std::size_t>((t.left + in_quadword - 1) / in_quadword, static_cast<std::size_t>(end - at) / 16);
        const auto done = std::min<std::size_t>(t.left, quadwords * in_quadword);
        if (t.format == 0) {
            auto next = t.next;
            for (std::size_t i = 0; i < quadwords; ++i) {
                const auto number = at[i * 16 + 8];
                if (bits(t.names, next * 4u, 4) == 14 && number >= 0x60 && number <= 0x62) found.messages.push_back({number, load<std::uint64_t>(at + i * 16)});
                if (++next == t.name_count) next = 0;
            }
        }
        if (t.format < 2) t.next = static_cast<std::uint8_t>((t.next + done) % t.name_count);
        t.left -= static_cast<std::uint32_t>(done);
        at += quadwords * 16;
    }
}

// Starting a program gives it the buffer that was just filled and turns to the other one.
void List::next_buffer() {
    vif.top = vif.next_top;
    vif.itop = vif.next_itop;
    vif.next_top = vif.second_buffer ? vif.base : (vif.base + vif.offset) & 0x3FF;
    vif.second_buffer = !vif.second_buffer;
}

std::size_t List::command(std::uint32_t code, std::size_t position, std::span<const std::uint8_t> stream, Vu1& vu1, Packets& packets) {
    const auto immediate = static_cast<std::uint16_t>(code);
    const auto number = code >> 16 & 0xFF;
    const auto operation = code >> 24 & 0x7F;
    if (operation >= 0x60) return unpack(code, position, stream);

    switch (operation) {
    case 0x00: break; // nop
    case 0x01: // stcycl
        vif.cycle_length = static_cast<std::uint8_t>(immediate);
        vif.write_length = static_cast<std::uint8_t>(immediate >> 8);
        break;
    case 0x02: // offset
        vif.offset = immediate & 0x3FF;
        vif.next_top = vif.base;
        vif.second_buffer = false;
        break;
    case 0x03: vif.base = immediate & 0x3FF; break;
    case 0x04: vif.next_itop = immediate & 0x3FF; break;
    case 0x05: vif.mode = immediate & 3; break;
    case 0x06: break; // mskpath3: holds back DMA channel 2, which is not part of a list
    case 0x07: vif.mark = immediate; break;
    case 0x10: case 0x11: case 0x13: break; // flush: programs and packets are done when their calls return
    case 0x14: case 0x15: // mscal, mscalf
        next_buffer();
        vu1.start(immediate * 8u % 0x4000, vif.top, vif.itop);
        break;
    case 0x17: // mscnt
        next_buffer();
        vu1.resume(vif.top, vif.itop);
        break;
    case 0x20: // stmask
        vif.mask = load<std::uint32_t>(payload(stream, position, 4).data());
        return position + 4;
    case 0x30: case 0x31: { // strow, stcol
        auto& target = operation == 0x30 ? vif.row : vif.column;
        std::memcpy(target.data(), payload(stream, position, 16).data(), 16);
        return position + 16;
    }
    case 0x4A: { // mpg
        const auto size = (number ? number : 256u) * 8;
        const auto program = payload(stream, position, size);
        const auto address = immediate * 8u % 0x4000;
        const auto fits = std::min<std::uint32_t>(size, 0x4000 - address);
        vu1.upload(address, program.first(fits));
        if (fits < size) vu1.upload(0, program.subspan(fits));
        return position + size;
    }
    case 0x50: case 0x51: { // direct, directhl
        const auto size = (immediate ? immediate : 0x10000u) * 16;
        packets.feed(Path::list, payload(stream, position, size));
        return position + size;
    }
    default: fail("unknown command", code);
    }
    return position;
}

std::size_t List::unpack(std::uint32_t code, std::size_t position, std::span<const std::uint8_t> stream) {
    const Elements elements(code);
    const bool masked = code & 0x10000000u;
    const auto [count, write, cycle, size] = Lengths(code, vif.cycle_length, vif.write_length, elements);
    const unsigned stride = std::max(cycle, write);
    const auto* source = payload(stream, position, size).data();
    const auto* end = stream.data() + stream.size();

    const unsigned start = (code & 0x3FF) + ((code & 0x8000) ? vif.next_top : 0);
    unsigned i = 0;
    if (!elements.colour && vif.mode != 1 && vif.mode != 2) { // all that the game sends; the loop below knows the rest
        Unpack u{data_.data(), start, count, write, cycle, stride, masked && vif.mask != 0, vif.mask, vif.row, vif.column};
        // Without gaps it is one quadword after the other. If the mask does the same in all four lines, the lines do not count either, unless
        // a lane comes from a column register (2): there is one for each line.
        if (write == cycle && write > 1) {
            const auto line = u.mask & 0xFFu;
            const bool from_column = (line & ~(line << 1) & 0xAAu) != 0;
            if (!u.masked || (!from_column && u.mask == line * 0x01010101u)) u.write = u.cycle = u.stride = 1;
        }
        if (!cycle) fill(u), i = count;
        else i = unpack_fast(elements, u, source, end);
    }
    for (; i < count; ++i) {
        const unsigned in_cycle = i % write;
        auto* target = data_.data() + (start + i / write * stride + in_cycle) % 1024 * 16;
        std::array<std::uint32_t, 4> lanes;
        std::memcpy(lanes.data(), target, 16);
        auto input = lanes;
        const bool filled = in_cycle >= cycle; // nothing from the list: the row registers take its place
        if (!filled) {
            elements.read(source, end, input);
            source += elements.size();
        }
        const unsigned line = std::min(in_cycle, 3u);
        for (unsigned lane = 0; lane < 4; ++lane) {
            const unsigned select = masked ? vif.mask >> (line * 8 + lane * 2) & 3 : 0;
            if (select == 3) continue; // write protected
            if (select == 2) lanes[lane] = vif.column[line];
            else if (select == 1 || filled) lanes[lane] = vif.row[lane];
            else {
                lanes[lane] = input[lane];
                if (!elements.colour && (vif.mode == 1 || vif.mode == 2)) lanes[lane] += vif.row[lane];
                if (!elements.colour && vif.mode == 2) vif.row[lane] = lanes[lane];
            }
        }
        std::memcpy(target, lanes.data(), 16);
    }
    return position + size;
}

} // namespace renderer
