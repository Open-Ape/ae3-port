#include "packets.h"

#include "bytes.h"
#include "memory.h"
#include "oddities.h" // common/

#include <algorithm>
#include <bit>
#include <cstdio>
#include <stdexcept>
#include <utility>

#include <smmintrin.h>

namespace renderer {
namespace {

// Registers that do something when written, or that decode_state() needs. The others are only kept.
// Those with a second one for context 2 have it at the next number.
enum : unsigned {
    prim = 0x00, rgbaq = 0x01, st = 0x02, uv = 0x03, xyzf2 = 0x04, xyz2 = 0x05, tex0 = 0x06, clamp = 0x08, fog = 0x0A,
    xyzf3 = 0x0C, xyz3 = 0x0D, tex1 = 0x14, tex2 = 0x16, xyoffset = 0x18, prmodecont = 0x1A, prmode = 0x1B,
    texclut = 0x1C, miptbp1 = 0x34, texa = 0x3B, fogcol = 0x3D, texflush = 0x3F, scissor = 0x40, alpha = 0x42, dthe = 0x45,
    colclamp = 0x46, test = 0x47, pabe = 0x49, fba = 0x4A, frame = 0x4C, zbuf = 0x4E, bitbltbuf = 0x50, trxpos = 0x51,
    trxreg = 0x52, trxdir = 0x53, hwreg = 0x54, no_register = 0x7F,
};

[[nodiscard]] float as_float(std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); }

} // namespace

Packets::Packets(Backend& backend, const Packets& s)
    : backend_(backend), registers_(s.registers_), path_(s.path_), r_(s.r_), g_(s.g_), b_(s.b_), a_(s.a_), fog_(s.fog_),
      s_(s.s_), t_(s.t_), q_(s.q_), u_(s.u_), v_(s.v_), corner_count_(s.corner_count_), draw_(s.draw_ + 1), kind_(s.kind_),
      draw_path_(s.draw_path_), state_(s.state_), picture_(s.picture_), picture_total_(s.picture_total_), picture_done_(s.picture_done_),
      waiting_(s.waiting_) {
    // The copied corners still refer to the source's vertices. The new draw number makes them acquire local indices.
    std::copy_n(s.corners_, 3, corners_);
    std::copy_n(s.palette_blocks_, 2, palette_blocks_);
}

void Packets::restore(const Registers& registers) {
    registers_ = registers;
    const auto colour = registers[rgbaq];
    r_ = static_cast<std::uint8_t>(colour);
    g_ = static_cast<std::uint8_t>(colour >> 8);
    b_ = static_cast<std::uint8_t>(colour >> 16);
    a_ = static_cast<std::uint8_t>(colour >> 24);
    s_ = as_float(registers[st]);
    t_ = as_float(registers[st] >> 32);
    u_ = static_cast<std::uint16_t>(bits(registers[uv], 0, 14));
    v_ = static_cast<std::uint16_t>(bits(registers[uv], 16, 14));
    fog_ = static_cast<std::uint8_t>(registers[fog] >> 56);
    state_changed_ = true;
}

void Packets::feed(Path path, std::span<const std::uint8_t> data) {
    if (data.size() % 16) throw std::runtime_error("GS packet: not whole quadwords");
    path_ = path;
    run_ended_ = true;
    auto& tag = tags_[static_cast<unsigned>(path)];
    const auto* at = data.data();
    const auto* const end = at + data.size();
    while (at < end) {
        if (!tag.left) {
            open(tag, at);
            at += 16;
        } else if (tag.format >= 2) { // a picture
            const auto quadwords = std::min<std::size_t>(tag.left, (end - at) / 16);
            add_picture(at, quadwords * 16);
            tag.left -= static_cast<std::uint32_t>(quadwords);
            at += quadwords * 16;
        } else if (tag.format == 0 && tag.name_count == 2 && tag.next == 0 && (tag.names & 0xFF) == (xyz2 << 4 | rgbaq) &&
                   bits(registers_[prim], 0, 3) == 0 && end - at >= 32) { // points: a colour and a position each
            const auto done = add_points(at, std::min<std::size_t>(tag.left / 2, (end - at) / 32));
            tag.left -= static_cast<std::uint32_t>(done * 2);
            at += done * 32;
        } else {
            if (tag.format == 0 && !tag.next) {
                const auto* const before = at;
                at = add_vertices(tag, at, end);
                if (at != before) continue;
            }
            // Packed: one register in a quadword. Otherwise two; the last may be only filling.
            const unsigned in_quadword = tag.format == 0 ? 1 : 2;
            for (unsigned i = 0; i < in_quadword && tag.left; ++i, --tag.left) {
                const auto name = bits(tag.names, tag.next * 4, 4);
                if (tag.format == 0) write_packed(name, load<std::uint64_t>(at), load<std::uint64_t>(at + 8));
                else write(name, load<std::uint64_t>(at + i * 8));
                if (++tag.next == tag.name_count) tag.next = 0;
            }
            at += 16;
        }
    }
}

void Packets::open(Tag& tag, const std::uint8_t* at) {
    const auto low = load<std::uint64_t>(at);
    tag.names = load<std::uint64_t>(at + 8);
    tag.format = static_cast<std::uint8_t>(bits(low, 58, 2));
    tag.name_count = static_cast<std::uint8_t>(bits(low, 60, 4) ? bits(low, 60, 4) : 16);
    tag.next = 0;
    tag.left = bits(low, 0, 15) * (tag.format < 2 ? tag.name_count : 1u);
    q_ = 1.0f;
    if (bits(low, 46, 1)) write(prim, bits(low, 47, 11));
}

// Nearly all vertices of the game come in one form: fog, texture coordinates, colour, position, one quadword for each. This does the
// same as write_packed() for each of them, for as many whole vertices as there are, and returns what follows. A tag of another form, or
// primitives that are neither triangles nor strips of them, stay as they are.
const std::uint8_t* Packets::add_vertices(Tag& tag, const std::uint8_t* at, const std::uint8_t* end) {
    constexpr std::uint64_t with_z32 = 0x512A, with_fog = 0x412A; // four names of registers, the first one lowest
    enum : unsigned { triangle = 3, strip = 4 };
    if (tag.name_count != 4) return at;
    const auto names = bits(tag.names, 0, 16);
    const auto type = bits(registers_[prim], 0, 3);
    if ((names != with_z32 && names != with_fog) || (type != triangle && type != strip)) return at;
    const auto count = std::min<std::size_t>(tag.left / 4, static_cast<std::size_t>(end - at) / 64);
    if (!count) return at;

    const auto load_whole = [](const std::uint8_t* from) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(from)); };
    // The lowest byte of each word, and the lower halves of the first two
    const auto bytes = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
    const std::uint32_t uv = u_ | std::uint32_t{v_} << 16;
    const auto one = _mm_castps_si128(_mm_set1_ps(1.0f));
    Vertex* out = vertices_.room(count + 3); // what this tag can add, with the corners of a strip that is going on
    std::uint32_t* index = indices_.room(count * 3);
    const auto* const last = at + (count - 1) * 64;
    for (const auto* const stop = at + count * 64; at < stop; at += 64) {
        const auto place = load_whole(at + 48), texture = load_whole(at + 16);
        const auto high = load<std::uint64_t>(at + 56);
        const bool hidden = high >> 47 & 1;
        const auto fog = names == with_fog ? bits(high, 36, 8) : bits(load<std::uint64_t>(at + 8), 36, 8);
        // Q = 0 becomes 1, as in write_packed(). -0 is 0 as well.
        const auto no_q = _mm_cmpeq_epi32(_mm_slli_epi32(texture, 1), _mm_setzero_si128());
        const auto stq = _mm_blendv_epi8(texture, one, _mm_and_si128(no_q, _mm_setr_epi32(0, 0, -1, 0)));

        auto& corner = corners_[corner_count_];
        corner.draw = 0;
        auto* const to = reinterpret_cast<std::uint8_t*>(&corner.vertex);
        const auto x = load<std::uint16_t>(at + 48), y = load<std::uint16_t>(at + 52);
        const auto z = names == with_fog ? bits(high, 4, 24) : static_cast<std::uint32_t>(high);
        const auto colour = _mm_shuffle_epi8(load_whole(at + 32), bytes);
        // The first half: position, depth, colour, S. The second: T, Q, texel coordinates, fog and "packed".
        const auto front = _mm_insert_epi32(_mm_cvtsi32_si128(static_cast<int>(x | std::uint32_t{y} << 16)), static_cast<int>(z), 1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(to), _mm_unpacklo_epi64(front, _mm_unpacklo_epi32(colour, stq)));
        const auto behind = _mm_insert_epi32(_mm_cvtsi32_si128(static_cast<int>(uv)), static_cast<int>(fog | 0x100u), 1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(to + 16), _mm_unpacklo_epi64(_mm_srli_si128(stq, 4), behind));
        (void)place;
        if (++corner_count_ < 3) continue;

        if (!hidden) {
            // Everything that can end the draw which is being joined
            if (picture_total_ || state_changed_ || run_ended_ || kind_ != Kind::triangles || path_ != draw_path_ || vertices_.size() >= most_vertices) {
                begin_primitive(Kind::triangles);
                ++counts_.primitives;
                const auto left = static_cast<std::size_t>(stop - at) / 64;
                out = vertices_.room(left + 3), index = indices_.room(left * 3);
            } else ++counts_.primitives;
            const auto number = [&](Corner& c) {
                if (c.draw != draw_) {
                    c.draw = draw_, c.index = static_cast<std::uint32_t>(vertices_.size());
                    *out++ = c.vertex, vertices_.take(1);
                }
                return c.index;
            };
            index[0] = number(corners_[0]), index[1] = number(corners_[1]), index[2] = number(corners_[2]);
            index += 3, indices_.take(3);
        }
        if (type == strip) corners_[0] = corners_[1], corners_[1] = corners_[2], corner_count_ = 2;
        else corner_count_ = 0;
    }

    // What the last vertex leaves in the registers
    registers_[st] = load<std::uint64_t>(last + 16);
    s_ = as_float(registers_[st]), t_ = as_float(registers_[st] >> 32);
    q_ = as_float(load<std::uint32_t>(last + 24));
    if (q_ == 0) q_ = 1;
    r_ = last[32], g_ = last[36], b_ = last[40], a_ = last[44];
    fog_ = static_cast<std::uint8_t>(bits(load<std::uint64_t>(last + 8), 36, 8));
    tag.left -= static_cast<std::uint32_t>(count * 4);
    return at;
}

// A packed quadword holds the fields of a register spread out, as a VU program computes them.
void Packets::write_packed(unsigned name, std::uint64_t low, std::uint64_t high) {
    const auto x = bits(low, 0, 16), y = bits(low, 32, 16);
    const bool draws = !bits(high, 47, 1);
    switch (name) {
    case prim: write(prim, bits(low, 0, 11)); break;
    case rgbaq: // leaves Q as it is
        r_ = static_cast<std::uint8_t>(low);
        g_ = static_cast<std::uint8_t>(low >> 32);
        b_ = static_cast<std::uint8_t>(high);
        a_ = static_cast<std::uint8_t>(high >> 32);
        break;
    case st:
        write(st, low);
        q_ = as_float(high);
        if (q_ == 0) q_ = 1;
        break;
    case uv: write(uv, bits(low, 0, 14) | bits(low, 32, 14) << 16); break;
    case xyzf2: add_vertex(x, y, bits(high, 4, 24), bits(high, 36, 8), draws, true); break;
    case xyz2: add_vertex(x, y, bits(high, 0, 32), fog_, draws, true); break;
    case xyzf3: add_vertex(x, y, bits(high, 4, 24), bits(high, 36, 8), false, true); break;
    case xyz3: add_vertex(x, y, bits(high, 0, 32), fog_, false, true); break;
    case fog: fog_ = static_cast<std::uint8_t>(bits(high, 36, 8)); break;
    case 0x0E: write(bits(high, 0, 8), low); break; // any register, by its number
    case 0x0F: break;                               // nothing
    default: write(name, low); break;
    }
}

void Packets::write(unsigned number, std::uint64_t value) {
    if (number >= registers_.size()) {
        if (number == no_register) return;
        char text[48];
        std::snprintf(text, sizeof text, "GS packet: unknown register 0x%02x", number);
        return ae3::odd(text); // there is nothing to write to
    }
    const auto before = std::exchange(registers_[number], value);
    switch (number) {
    case prim:
        corner_count_ = 0;
        run_ended_ = true;
        state_changed_ |= before != value;
        break;
    case rgbaq:
        r_ = static_cast<std::uint8_t>(value);
        g_ = static_cast<std::uint8_t>(value >> 8);
        b_ = static_cast<std::uint8_t>(value >> 16);
        a_ = static_cast<std::uint8_t>(value >> 24);
        q_ = as_float(value >> 32);
        if (q_ == 0) q_ = 1; // as the console model
        break;
    case st:
        s_ = as_float(value);
        t_ = as_float(value >> 32);
        break;
    case uv:
        u_ = static_cast<std::uint16_t>(bits(value, 0, 14));
        v_ = static_cast<std::uint16_t>(bits(value, 16, 14));
        break;
    case xyzf2: case xyzf3:
        add_vertex(bits(value, 0, 16), bits(value, 16, 16), bits(value, 32, 24), bits(value, 56, 8), number == xyzf2,
                   false);
        break;
    case xyz2: case xyz3:
        add_vertex(bits(value, 0, 16), bits(value, 16, 16), bits(value, 32, 32), fog_, number == xyz2, false);
        break;
    case fog: fog_ = static_cast<std::uint8_t>(value >> 56); break;
    case tex0: case tex0 + 1:
        state_changed_ |= before != value;
        write_texture(number - tex0, value);
        place_smaller(number - tex0);
        break;
    case tex2: case tex2 + 1: { // changes the format and the palette of TEX0
        constexpr auto fields = 0x3Full << 20 | ~0ull << 37;
        state_changed_ = true;
        write_texture(number - tex2, (registers_[tex0 + number - tex2] & ~fields) | (value & fields));
        break;
    }
    case texflush:
        end_draw();
        send_picture();
        (waiting_.load ? waiting_.flush_after : waiting_.flush_before) = true;
        break;
    case trxdir: begin_transfer(); break;
    case hwreg: {
        std::uint8_t data[8];
        store(data, value);
        add_picture(data, sizeof data);
        break;
    }
    default: state_changed_ |= before != value; break;
    }
}

void Packets::write_texture(unsigned context, std::uint64_t value) {
    registers_[tex0 + context] = value;
    load_palette(value);
}

// With bit 9 of TEX1 (MTBA), a write of TEX0 also says where the three smaller pictures are: one behind the other, each at the begin of a block and as if
// all were square. Only for textures of at least 32 columns, and not for depth pictures (PCSX2). A later write of MIPTBP1 comes first again.
void Packets::place_smaller(unsigned context) {
    const auto texture = registers_[tex0 + context];
    if (!bits(registers_[tex1 + context], 9, 1) || bits(texture, 26, 4) < 5) return;
    std::uint32_t depth = 0; // bits of a texel. Other formats are for depth pictures, or none; whoever draws with them hears of it
    switch (bits(texture, 20, 6)) {
    case 0x00: depth = 32; break;
    case 0x01: depth = 24; break;
    case 0x02: case 0x0A: depth = 16; break;
    case 0x13: case 0x1B: depth = 8; break;
    case 0x14: case 0x24: case 0x2C: depth = 4; break;
    default: return;
    }
    auto block = bits(texture, 0, 14), width64 = bits(texture, 14, 6);
    auto width = 1u << bits(texture, 26, 4), height = std::max(1u << bits(texture, 30, 4), width);
    std::uint64_t places = 0;
    for (unsigned i = 0; i < 3; ++i) {
        block += (width * height * depth / 8 + 255) / 256;
        width64 = std::max(width64 >> 1, 1u), width = std::max(width >> 1, 1u), height = std::max(height >> 1, 1u);
        places |= std::uint64_t{(block & 0x3FFF) | width64 << 14} << (i * 20);
    }
    state_changed_ |= std::exchange(registers_[miptbp1 + context], places) != places;
}

// Every write of TEX0 can also load the palette. Two of the ways to ask for it compare with the last place.
void Packets::load_palette(std::uint64_t tex0) {
    const auto block = bits(tex0, 37, 14);
    const auto way = bits(tex0, 61, 3);
    const auto format = Format(bits(tex0, 20, 6));
    if (!is_indexed(format) || way == 0 || way > 5) return;
    if (way >= 4 && palette_blocks_[way - 4] == block) return;
    if (way >= 2) palette_blocks_[way % 2] = block;

    PaletteLoad load;
    load.block = static_cast<std::uint16_t>(block);
    load.format = Format(bits(tex0, 51, 4));
    if (load.format != Format::C32 && load.format != Format::C24 && !is_16bit(load.format)) return; // no palette has it
    load.four_bit = has_4bit_index(format);
    load.offset = static_cast<std::uint8_t>(bits(tex0, 56, 5));
    load.straight = bits(tex0, 55, 1);
    if (load.straight) {
        load.width64 = static_cast<std::uint8_t>(bits(registers_[texclut], 0, 6));
        load.x = static_cast<std::uint16_t>(bits(registers_[texclut], 6, 6) * 16);
        load.y = static_cast<std::uint16_t>(bits(registers_[texclut], 12, 10));
    }
    end_draw();
    send_picture();
    // The game writes TEX0 many times without drawing, often with a palette place that holds the picture itself. A load
    // that the next one replaces is dropped. The flush makes sure that the texture buffer does not remember it either.
    if (waiting_.load) {
        const auto& old = waiting_.palette;
        const bool replaced = old.format == load.format && old.offset == load.offset && old.straight == load.straight &&
                              (old.four_bit || !load.four_bit);
        if (replaced && (waiting_.flush_before || waiting_.flush_after)) waiting_ = {.flush_before = true};
        else send_waiting();
    }
    waiting_.load = true;
    waiting_.palette = load;
}

void Packets::send_waiting() {
    if (waiting_.flush_before) backend_.flush_textures();
    if (waiting_.load) backend_.load_palette(waiting_.palette);
    if (waiting_.flush_after) backend_.flush_textures();
    waiting_ = {};
}

void Packets::add_vertex(std::uint32_t x, std::uint32_t y, std::uint32_t z, unsigned fog, bool draws, bool packed) {
    enum : unsigned { point, line, line_strip, triangle, strip, fan, sprite, none };
    const auto type = bits(registers_[prim], 0, 3);
    if (type == none) return;

    Corner& corner = corners_[corner_count_++];
    corner.draw = 0;
    corner.vertex = {static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y), z, r_, g_, b_, a_, s_, t_, q_, u_, v_,
                     static_cast<std::uint8_t>(fog), packed};
    const auto kind = type == point ? Kind::points : type <= line_strip ? Kind::lines
                    : type == sprite ? Kind::sprites : Kind::triangles;
    if (corner_count_ < corners(kind)) return;

    if (draws) add_primitive(kind);
    switch (type) { // what the next primitive uses again
    case line_strip:
        corners_[0] = corners_[1];
        corner_count_ = 1;
        break;
    case strip:
        corners_[0] = corners_[1];
        corners_[1] = corners_[2];
        corner_count_ = 2;
        break;
    case fan:
        corners_[1] = corners_[2];
        corner_count_ = 2;
        break;
    default: corner_count_ = 0; break;
    }
}

// Ends the draw that is being joined if the next primitive does not belong to it.
void Packets::begin_primitive(Kind kind) {
    send_picture();
    counts_.runs += run_ended_ || state_changed_;
    run_ended_ = false;
    if (kind != kind_ || path_ != draw_path_) end_draw();
    if (state_changed_) {
        const auto state = decode_state();
        if (!(state == state_)) end_draw();
        state_ = state;
        state_changed_ = false;
    }
    if (vertices_.size() >= most_vertices) end_draw();
    kind_ = kind;
    draw_path_ = path_;
}

void Packets::add_primitive(Kind kind) {
    begin_primitive(kind);
    ++counts_.primitives;
    if (points_.count) end_draw(); // in their order
    for (unsigned i = 0; i < corners(kind); ++i) {
        Corner& corner = corners_[i];
        if (corner.draw != draw_) {
            corner.draw = draw_;
            corner.index = static_cast<std::uint32_t>(vertices_.size());
            vertices_.push(corner.vertex);
        }
        indices_.push(corner.index);
    }
}

// Pairs of a packed RGBAQ and XYZ2, while the primitive is a point. Returns how many it has taken.
std::size_t Packets::add_points(const std::uint8_t* at, std::size_t pairs) {
    begin_primitive(Kind::points);
    counts_.primitives += pairs;
    const auto& s = state_;
    const auto& clip = s.scissor;
    const bool plain = s.frame.format == Format::C32 && !s.frame.keep && s.depth.test == DepthTest::always && !s.depth.write && !s.fog.on &&
                       s.alpha_test.compare == Compare::always && s.target_alpha_test == TargetAlphaTest::off && !s.blend.on && !s.set_alpha &&
                       !s.antialias && clip.x1 >= clip.x0 && clip.y1 >= clip.y0 && clip.x1 < s.frame.width64 * 64;
    if (!plain) { // one after the other, as everything else
        for (std::size_t i = 0; i < pairs; ++i, at += 32) {
            write_packed(rgbaq, load<std::uint64_t>(at), load<std::uint64_t>(at + 8));
            write_packed(xyz2, load<std::uint64_t>(at + 16), load<std::uint64_t>(at + 24));
        }
        return pairs;
    }
    if (!indices_.empty()) end_draw(); // in their order
    auto& p = points_;
    if (!p.count) {
        const std::uint32_t width = clip.x1 - clip.x0 + 1u, height = clip.y1 - clip.y0 + 1u;
        if (width != p.width || height != p.height) {
            p.width = width, p.height = height;
            p.colours.assign(std::size_t{width} * height, 0);
            p.there.assign(std::size_t{width} * height, 0);
        }
        p.x0 = width, p.y0 = height, p.x1 = p.y1 = 0;
    }
    const std::uint32_t left = (s.offset_x >> 4) + clip.x0, top = (s.offset_y >> 4) + clip.y0;
    for (std::size_t i = 0; i < pairs; ++i, at += 32) {
        r_ = at[0], g_ = at[4], b_ = at[8], a_ = at[12];
        const auto high = load<std::uint64_t>(at + 24);
        const std::uint32_t x = (load<std::uint16_t>(at + 16) >> 4) - left, y = (load<std::uint16_t>(at + 20) >> 4) - top;
        if (x >= p.width || y >= p.height || bits(high, 47, 1)) continue; // outside, or it only moves on
        const auto place = std::size_t{y} * p.width + x;
        p.colours[place] = r_ | g_ << 8 | b_ << 16 | std::uint32_t{a_} << 24;
        p.count += !p.there[place];
        p.there[place] = 1;
        p.x0 = std::min(p.x0, x), p.x1 = std::max(p.x1, x + 1), p.y0 = std::min(p.y0, y), p.y1 = std::max(p.y1, y + 1);
    }
    corner_count_ = 0;
    return pairs;
}

void Packets::send_points() {
    auto& p = points_;
    const std::uint32_t width = p.x1 - p.x0, height = p.y1 - p.y0;
    const auto count = std::exchange(p.count, 0);
    const bool whole = count == std::size_t{width} * height;
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (std::uint32_t y = p.y0; y < p.y1; ++y) {
        const auto row = std::size_t{y} * p.width;
        if (whole) {
            const auto* from = reinterpret_cast<const std::uint8_t*>(&p.colours[row + p.x0]);
            p.data.insert(p.data.end(), from, from + std::size_t{width} * 4);
        } else {
            for (std::uint32_t x = p.x0; x < p.x1; ++x) {
                if (!p.there[row + x]) continue;
                const auto c = p.colours[row + x];
                Vertex v;
                v.x = static_cast<std::uint16_t>((x + state_.scissor.x0 + (state_.offset_x >> 4)) << 4);
                v.y = static_cast<std::uint16_t>((y + state_.scissor.y0 + (state_.offset_y >> 4)) << 4);
                v.r = static_cast<std::uint8_t>(c), v.g = static_cast<std::uint8_t>(c >> 8), v.b = static_cast<std::uint8_t>(c >> 16), v.a = static_cast<std::uint8_t>(c >> 24);
                v.packed = true;
                indices.push_back(static_cast<std::uint32_t>(vertices.size()));
                vertices.push_back(v);
                if (vertices.size() == most_vertices) {
                    backend_.draw({Kind::points, draw_path_, state_, vertices, indices});
                    vertices.clear(), indices.clear();
                }
            }
        }
        std::fill_n(p.there.begin() + static_cast<std::ptrdiff_t>(row + p.x0), width, std::uint8_t{0});
    }
    if (whole) {
        const Area to{static_cast<std::uint16_t>(state_.frame.page * 32), state_.frame.width64, Format::C32,
                      static_cast<std::uint16_t>(p.x0 + state_.scissor.x0), static_cast<std::uint16_t>(p.y0 + state_.scissor.y0),
                      static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height)};
        backend_.upload({to, 0, width * height, p.data});
        p.data.clear();
    } else if (!vertices.empty()) backend_.draw({Kind::points, draw_path_, state_, vertices, indices});
}

void Packets::end_draw() {
    if (points_.count) {
        send_waiting();
        send_points();
    }
    if (indices_.empty()) return;
    send_waiting();
    if (original_only_ && kind_ == Kind::triangles && draw_path_ == Path::program) {
        auto clean = state_;
        clean.original_only = true;
        backend_.draw({kind_, draw_path_, clean, vertices_, indices_});
    } else backend_.draw({kind_, draw_path_, state_, vertices_, indices_});
    vertices_.clear();
    indices_.clear();
    ++draw_;
}

void Packets::finish() {
    end_draw();
    original_only_ = false;
    send_picture();
    send_waiting();
}

void Packets::drop() noexcept {
    figures_ = {};
    original_only_ = false;
    tags_[0] = tags_[1] = {};
    corner_count_ = 0;
    vertices_.clear();
    indices_.clear();
    ++draw_;
    points_.count = 0;
    std::ranges::fill(points_.there, std::uint8_t{0});
    picture_total_ = picture_done_ = 0;
    picture_data_.clear();
    waiting_ = {};
    palette_blocks_[0] = palette_blocks_[1] = no_block; // a load may be among what is dropped
    state_changed_ = run_ended_ = true;
}

void Packets::begin_transfer() {
    end_draw();
    send_picture();
    picture_data_.clear(); // a pixel of the last picture that was not complete
    picture_total_ = picture_done_ = 0;
    const auto buffer = registers_[bitbltbuf], position = registers_[trxpos], size = registers_[trxreg];
    const auto area = [&](unsigned at, unsigned corner) {
        return Area{static_cast<std::uint16_t>(bits(buffer, at, 14)),
                    static_cast<std::uint8_t>(std::max(bits(buffer, at + 16, 6), 1u)), to_format(bits(buffer, at + 24, 6)),
                    static_cast<std::uint16_t>(bits(position, corner, 11)),
                    static_cast<std::uint16_t>(bits(position, corner + 16, 11)),
                    static_cast<std::uint16_t>(bits(size, 0, 12)), static_cast<std::uint16_t>(bits(size, 32, 12))};
    };
    if (!bits(size, 0, 12) || !bits(size, 32, 12)) return;
    switch (bits(registers_[trxdir], 0, 2)) {
    case 0:
        picture_ = area(32, 32);
        picture_total_ = std::uint32_t{picture_.width} * picture_.height;
        break;
    case 1:
        send_waiting();
        backend_.start_download(area(0, 0));
        break;
    case 2:
        send_waiting();
        backend_.copy({area(0, 0), area(32, 32), bits(position, 60, 1) != 0, bits(position, 59, 1) != 0});
        break;
    default: break; // ends a transfer
    }
}

// The data of a picture can come in any number of pieces, one tag holds at most 512 KB.
void Packets::add_picture(const std::uint8_t* data, std::size_t size) {
    if (!picture_total_) return; // more than the picture has: the GS ignores it as well
    end_draw();
    const auto left = std::uint64_t{picture_total_ - picture_done_} * bits_in_transfer(picture_.format);
    const auto missing = static_cast<std::size_t>((left + 7) / 8) - picture_data_.size();
    if (picture_data_.empty() && size >= missing) { // all that is left of it, so it need not be collected
        send_waiting();
        const auto first = std::exchange(picture_done_, picture_total_);
        backend_.upload({picture_, first, std::exchange(picture_total_, 0) - first, {data, missing}});
        return;
    }
    picture_data_.insert(picture_data_.end(), data, data + std::min(size, missing));
    if (size >= missing) send_picture();
}

void Packets::send_picture() {
    if (picture_data_.empty()) return;
    const auto pixel_bits = bits_in_transfer(picture_.format);
    const auto pixels = std::min(static_cast<std::uint32_t>(picture_data_.size() * 8 / pixel_bits),
                                 picture_total_ - picture_done_);
    const auto used = (std::size_t{pixels} * pixel_bits + 7) / 8; // a 24-bit pixel can lie in two packets
    if (!pixels) return;
    send_waiting();
    backend_.upload({picture_, picture_done_, pixels, std::span(picture_data_).first(used)});
    picture_done_ += pixels;
    if (picture_done_ == picture_total_) picture_total_ = 0;
    picture_data_.erase(picture_data_.begin(), picture_data_.begin() + static_cast<std::ptrdiff_t>(used));
}

// PRIM holds the switches of a primitive, unless PRMODECONT takes them from PRMODE.
unsigned Packets::drawing_bits() const {
    return bits(registers_[registers_[prmodecont] & 1 ? prim : prmode], 0, 11);
}

State Packets::decode_state() const {
    const auto drawing = drawing_bits();
    const auto flag = [&](unsigned bit) { return (drawing >> bit & 1) != 0; };
    const unsigned context = flag(9);
    const auto get = [&](unsigned number) { return registers_[number + context]; };
    const auto u8 = [](std::uint32_t v) { return static_cast<std::uint8_t>(v); };
    const auto u16 = [](std::uint32_t v) { return static_cast<std::uint16_t>(v); };
    State s;

    const auto frames = get(frame);
    s.frame = {u16(bits(frames, 0, 9)), u8(std::max(bits(frames, 16, 6), 1u)), to_format(bits(frames, 24, 6)),
               bits(frames, 32, 32)};
    if (is_indexed(s.frame.format)) throw std::runtime_error("GS packet: a frame in a format without colours");
    s.scissor = {u16(bits(get(scissor), 0, 11)), u16(bits(get(scissor), 32, 11)), u16(bits(get(scissor), 16, 11)),
                 u16(bits(get(scissor), 48, 11))};
    s.offset_x = u16(bits(get(xyoffset), 0, 16));
    s.offset_y = u16(bits(get(xyoffset), 32, 16));

    const auto tests = get(test);
    if (bits(tests, 0, 1) && Compare(bits(tests, 1, 3)) != Compare::always)
        s.alpha_test = {Compare(bits(tests, 1, 3)), u8(bits(tests, 4, 8)), AlphaFail(bits(tests, 12, 2))};
    if (bits(tests, 14, 1)) s.target_alpha_test = bits(tests, 15, 1) ? TargetAlphaTest::set : TargetAlphaTest::clear;

    const auto depths = get(zbuf);
    s.depth.test = DepthTest(bits(tests, 17, 2));
    s.depth.write = !bits(depths, 32, 1);
    if (s.depth.write || s.depth.test > DepthTest::always) {
        s.depth.page = u16(bits(depths, 0, 9));
        s.depth.format = to_format(bits(depths, 24, 4) | 0x30);
    }

    s.smooth = flag(3);
    s.antialias = flag(7);
    s.dither = registers_[dthe] & 1;
    s.clamp_colour = registers_[colclamp] & 1;
    s.set_alpha = get(fba) & 1;
    if (flag(5)) {
        const auto colour = registers_[fogcol];
        s.fog = {true, u8(bits(colour, 0, 8)), u8(bits(colour, 8, 8)), u8(bits(colour, 16, 8))};
    }
    if (flag(6)) {
        const auto blend = get(alpha);
        // 3 is a reserved value; the console model reads it as zero, or as the fixed factor.
        const auto colour = [&](unsigned at) { return BlendColour(std::min(bits(blend, at, 2), 2u)); };
        s.blend = {true, colour(0), colour(2), colour(6), BlendFactor(std::min(bits(blend, 4, 2), 2u)), 0,
                   bits(registers_[pabe], 0, 1) != 0};
        if (s.blend.factor == BlendFactor::fixed) s.blend.fixed = u8(bits(blend, 32, 8));
    }
    if (!flag(4)) return s;

    auto& t = s.texture;
    const auto texture = get(tex0);
    t.on = true;
    t.block = u16(bits(texture, 0, 14));
    t.width64 = u8(bits(texture, 14, 6));
    t.format = to_format(bits(texture, 20, 6));
    t.log2_width = u8(std::min(bits(texture, 26, 4), 10u));
    t.log2_height = u8(std::min(bits(texture, 30, 4), 10u));
    t.use_alpha = bits(texture, 34, 1);
    t.combine = Combine(bits(texture, 35, 2));
    t.texel_coordinates = flag(8);
    // The console model filters if either direction, larger or smaller, asks for it. It has no smaller pictures; Direct3D11 has.
    const auto sampling = get(tex1);
    const auto smaller = bits(sampling, 6, 3);
    t.linear = bits(sampling, 5, 1) || smaller == 1 || smaller >= 4;
    const bool fixed_level = bits(sampling, 0, 1); // LCM: the game never has it
    if (const auto levels = bits(sampling, 2, 3); smaller >= 2 && levels && !fixed_level && !t.texel_coordinates) {
        const auto places = get(miptbp1);
        t.levels = u8(std::min<std::uint32_t>(levels, 3));
        t.level_shift = u8(bits(sampling, 19, 2));
        t.level_offset = static_cast<std::int16_t>(static_cast<int>(bits(sampling, 32, 12) ^ 0x800) - 0x800);
        t.mix_levels = smaller == 3 || smaller == 5;
        for (unsigned i = 0; i < t.levels; ++i) t.smaller[i] = {u16(bits(places, i * 20, 14)), u8(bits(places, i * 20 + 14, 6))};
    }
    const auto wrap = get(clamp);
    const auto axis = [&](unsigned mode, unsigned low, unsigned high) {
        WrapAxis a{Wrap(bits(wrap, mode, 2))};
        if (a.mode >= Wrap::region_clamp) a.min = u16(bits(wrap, low, 10)), a.max = u16(bits(wrap, high, 10));
        return a;
    };
    t.u = axis(0, 4, 14);
    t.v = axis(2, 24, 34);
    auto colours = t.format;
    if (is_indexed(t.format)) {
        colours = to_format(bits(texture, 51, 4));
        t.palette = {colours, u8(bits(texture, 56, 5)), bits(texture, 55, 1) != 0};
    }
    if (colours != Format::C32 && colours != Format::Z32) {
        const auto expansion = registers_[texa];
        t.alpha0 = u8(bits(expansion, 0, 8));
        if (is_16bit(colours)) t.alpha1 = u8(bits(expansion, 32, 8));
        t.black_is_clear = bits(expansion, 15, 1);
    }
    return s;
}

} // namespace renderer
