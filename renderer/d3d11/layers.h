// How a draw that has to see what it has drawn itself is cut into parts. Needs nothing of Direct3D.
#pragma once

#include "buffer.h"
#include "state.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

#include <emmintrin.h>

namespace renderer::d3d11 {

struct Flat { // a triangle on the screen
    std::int64_t x[3], y[3];
};
// Neither one has all of the other on the outer side of an edge.
[[nodiscard]] inline bool overlap(const Flat& a, const Flat& b) {
    const auto apart = [](const Flat& p, const Flat& q) {
        const auto turn = (p.x[1] - p.x[0]) * (p.y[2] - p.y[0]) - (p.x[2] - p.x[0]) * (p.y[1] - p.y[0]);
        if (!turn) return true; // no area
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            bool outside = true;
            for (int k = 0; k < 3 && outside; ++k) {
                const auto side = (p.x[j] - p.x[i]) * (q.y[k] - p.y[i]) - (p.y[j] - p.y[i]) * (q.x[k] - p.x[i]);
                outside = turn > 0 ? side <= 0 : side >= 0;
            }
            if (outside) return true;
        }
        return false;
    };
    return !apart(a, b) && !apart(b, a);
}

// For each triangle of a draw the first run after all those it covers. Foliage has thousands of triangles in one draw, dozens of them over
// each other, so the comparisons decide how long a field takes:
//  - The picture is cut into cells, and only triangles in the same cell are compared. Those that touch many cells are in one list more, at
//    which everyone looks.
//  - A cell has its triangles in the order of the draw, in groups of eight whose boxes and runs are compared at once. The search begins at
//    the end, where the high runs mostly are, and tests only what can still raise the run.
//  - Two that share several cells are tested in the first of them alone, the one at the top left.
class Layers {
public:
    struct Box { // in sixteenths of a pixel
        std::uint16_t x0, y0, x1, y1;
    };
    // Fills boxes() and runs(), and returns how many runs there are.
    std::uint32_t make(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices) {
        const auto count = indices.size() / 3, compared = std::min<std::size_t>(count, most_compared);
        boxes_.clear(), runs_.clear(), edges_.clear();
        auto* const boxes = boxes_.room(count);
        auto* const edges = edges_.room(compared);
        auto* const runs = runs_.room(count);
        boxes_.take(count), edges_.take(compared), runs_.take(count);
        std::uint32_t x0 = 0xFFFF, y0 = 0xFFFF, x1 = 0, y1 = 0;
        std::uint64_t width = 0, height = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const Vertex* const corners[3]{&vertices[indices[i * 3]], &vertices[indices[i * 3 + 1]], &vertices[indices[i * 3 + 2]]};
            auto& b = boxes[i];
            b.x0 = std::min({corners[0]->x, corners[1]->x, corners[2]->x}), b.x1 = std::max({corners[0]->x, corners[1]->x, corners[2]->x});
            b.y0 = std::min({corners[0]->y, corners[1]->y, corners[2]->y}), b.y1 = std::max({corners[0]->y, corners[1]->y, corners[2]->y});
            if (i >= compared) continue;
            edges[i] = Edges(*corners[0], *corners[1], *corners[2], b);
            x0 = std::min<std::uint32_t>(x0, b.x0), x1 = std::max<std::uint32_t>(x1, b.x1), y0 = std::min<std::uint32_t>(y0, b.y0), y1 = std::max<std::uint32_t>(y1, b.y1);
            width += static_cast<std::uint32_t>(b.x1 - b.x0), height += static_cast<std::uint32_t>(b.y1 - b.y0);
        }
        // Cells about twice as large as the triangles, so that most touch one or two in each direction. A power of two: a shift finds the cell.
        const auto cut = [&](std::uint32_t from, std::uint32_t to, std::uint64_t sizes) {
            const auto size = std::max({static_cast<std::uint32_t>(sizes * 2 / std::max<std::size_t>(compared, 1)), (to - from) / most_columns + 1, 1u});
            return std::bit_width(size - 1);
        };
        if (!compared) x0 = y0 = 0;
        const auto across = cut(x0, x1, width), down = cut(y0, y1, height);
        const auto columns = ((x1 - x0) >> across) + 1, rows = ((y1 - y0) >> down) + 1;
        const auto cells_of = [&](const Box& b) {
            return Cells{(b.x0 - x0) >> across, (b.y0 - y0) >> down, (b.x1 - x0) >> across, (b.y1 - y0) >> down};
        };
        // How much room each cell needs. The last one is for the large triangles.
        const std::size_t large = std::size_t{columns} * rows;
        cells_.assign(large + 1, {});
        places_.clear();
        auto* const places = places_.room(compared);
        places_.take(compared);
        for (std::size_t i = 0; i < compared; ++i) {
            places[i] = cells_of(boxes[i]);
            if (!edges[i].area) continue; // it covers nothing, and nothing covers it
            const auto& p = places[i];
            if (p.number() > most_cells) ++cells_[large].size;
            else for (auto y = p.top; y <= p.bottom; ++y)
                for (auto x = p.left; x <= p.right; ++x) ++cells_[y * columns + x].size;
        }
        std::uint32_t room = 0; // groups of eight
        for (auto& cell : cells_) cell.first = std::exchange(room, room + (cell.size + 7) / 8), cell.size = 0;
        lists_.clear();
        if (room) (void)lists_.room(room), lists_.take(room);

        std::uint32_t number = 1;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t run = 0;
            if (i >= compared) run = i == compared ? number : number - 1; // all the rest: one run more
            else if (edges[i].area) {
                const auto& p = places[i];
                run = search(cells_[large], boxes[i], edges[i], edges, run);
                for (auto y = p.top; y <= p.bottom; ++y)
                    for (auto x = p.left; x <= p.right; ++x)
                        run = search(cells_[y * columns + x], boxes[i], edges[i], edges, run, p.earlier(x, y));
                if (p.number() > most_cells) insert(cells_[large], boxes[i], i, run);
                else for (auto y = p.top; y <= p.bottom; ++y)
                    for (auto x = p.left; x <= p.right; ++x) insert(cells_[y * columns + x], boxes[i], i, run, p.earlier(x, y));
            }
            runs[i] = run;
            number = std::max(number, run + 1);
        }
        return number;
    }
    [[nodiscard]] std::span<const Box> boxes() const { return boxes_; }
    [[nodiscard]] std::span<const std::uint32_t> runs() const { return runs_; }

private:
    static constexpr std::uint32_t most_columns = 48, most_cells = 36, most_compared = 8192;
    static_assert(most_compared == 1u << 13); // the two bits above the number of a triangle are for earlier()

    // A triangle for overlap() in words of 16 bits. That is enough for two whose boxes meet if none is wider or higher than 1023 pixels.
    struct Edges {
        Edges() = default;
        Edges(const Vertex& a, const Vertex& b, const Vertex& c, const Box& box) {
            const int x[3]{a.x, b.x, c.x}, y[3]{a.y, b.y, c.y};
            const auto turn = std::int64_t{x[1] - x[0]} * (y[2] - y[0]) - std::int64_t{x[2] - x[0]} * (y[1] - y[0]);
            area = turn != 0;
            const int second = turn > 0 ? 1 : 2, third = 3 - second; // the inner side is always the same one
            const int order[4]{0, second, third, 0};
            short_enough = box.x1 - box.x0 < 16384 && box.y1 - box.y0 < 16384;
            for (int i = 0; i < 4; ++i) {
                corner[i * 2] = static_cast<std::int16_t>(x[order[i]]), corner[i * 2 + 1] = static_cast<std::int16_t>(y[order[i]]);
                if (i == 3) break;
                const int dx = x[order[i + 1]] - x[order[i]], dy = y[order[i + 1]] - y[order[i]];
                normal[i * 2] = static_cast<std::int16_t>(-dy), normal[i * 2 + 1] = static_cast<std::int16_t>(dx);
            }
        }
        [[nodiscard]] Flat flat() const {
            Flat f;
            for (int i = 0; i < 3; ++i) f.x[i] = static_cast<std::uint16_t>(corner[i * 2]), f.y[i] = static_cast<std::uint16_t>(corner[i * 2 + 1]);
            return f;
        }
        std::int16_t corner[8]; // x and y of all three, and the first once more
        std::int16_t normal[8]{}; // of the edges between them
        bool area, short_enough;
    };
    // For each edge of p, in the sign bits of the first three numbers, whether at least one corner of q lies on its inner side
    [[nodiscard]] static __m128i reaches_inside(const Edges& p, const Edges& q) {
        const auto from = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p.corner));
        const auto normals = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p.normal));
        const auto inside = [&](int i) {
            int corner;
            std::memcpy(&corner, q.corner + i * 2, 4);
            return _mm_madd_epi16(_mm_sub_epi16(from, _mm_set1_epi32(corner)), normals);
        };
        return _mm_or_si128(inside(0), _mm_or_si128(inside(1), inside(2)));
    }
    [[nodiscard]] static bool covers(const Edges& p, const Edges& q) {
        if (!p.short_enough || !q.short_enough) return overlap(p.flat(), q.flat());
        const auto both = _mm_and_si128(reaches_inside(p, q), reaches_inside(q, p));
        return (_mm_movemask_ps(_mm_castsi128_ps(both)) & 7) == 7;
    }

    struct Cells {
        std::uint32_t left, top, right, bottom;
        // Whether the box also reaches the cell on the left and the one above. If both of two do, they have met there already.
        [[nodiscard]] unsigned earlier(unsigned x, unsigned y) const { return (x != left ? 1u << 13 : 0u) | (y != top ? 1u << 14 : 0u); }
        [[nodiscard]] std::uint32_t number() const { return (right - left + 1) * (bottom - top + 1); }
    };
    // `run` is the one after that of the triangle, so that a place without a triangle (0) never counts. The coordinates have the highest bit
    // turned, because SSE2 compares numbers with a sign.
    struct Cell {
        std::uint32_t first = 0, size = 0, highest = 0;
    };
    struct Group {
        std::uint16_t x0[8], y0[8], x1[8], y1[8], run[8], triangle[8];
    };
    static constexpr std::uint16_t top_bit = 0x8000;

    // The run after the highest one in the cell that the triangle covers, if that is higher than `run`
    [[nodiscard]] std::uint32_t search(const Cell& cell, const Box& box, const Edges& triangle, const Edges* all,
                                       std::uint32_t run, unsigned earlier = 0) const {
        if (run >= cell.highest) return run;
        const auto load = [](const std::uint16_t* from) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(from)); };
        const auto each = [](unsigned value) { return _mm_set1_epi16(static_cast<short>(value ^ top_bit)); };
        const auto x0 = each(box.x0), y0 = each(box.y0), x1 = each(box.x1), y1 = each(box.y1);
        for (auto end = cell.first + (cell.size + 7) / 8; end > cell.first;) {
            const auto& g = lists_.data()[--end];
            const auto first = _mm_cmpeq_epi16(_mm_and_si128(load(g.triangle), _mm_set1_epi16(static_cast<short>(earlier))), _mm_setzero_si128());
            const auto meets = _mm_and_si128(_mm_and_si128(_mm_cmpgt_epi16(x1, load(g.x0)), _mm_cmpgt_epi16(load(g.x1), x0)),
                                             _mm_and_si128(_mm_cmpgt_epi16(y1, load(g.y0)), _mm_cmpgt_epi16(load(g.y1), y0)));
            const auto higher = _mm_cmpgt_epi16(load(g.run), _mm_set1_epi16(static_cast<short>(run)));
            const auto candidates = _mm_and_si128(_mm_and_si128(first, meets), higher);
            auto left = static_cast<unsigned>(_mm_movemask_epi8(_mm_packs_epi16(candidates, _mm_setzero_si128())));
            while (left) {
                const auto k = static_cast<unsigned>(std::bit_width(left)) - 1;
                if (g.run[k] > run && covers(triangle, all[g.triangle[k] & (most_compared - 1)])) {
                    run = g.run[k];
                    if (run == cell.highest) return run;
                }
                left ^= 1u << k;
            }
        }
        return run;
    }
    void insert(Cell& cell, const Box& box, std::uint32_t triangle, std::uint32_t run, unsigned earlier = 0) {
        auto& g = lists_.data()[cell.first + cell.size / 8];
        const auto at = cell.size++ % 8;
        if (!at) g = {};
        cell.highest = std::max(cell.highest, run + 1);
        g.x0[at] = box.x0 ^ top_bit, g.y0[at] = box.y0 ^ top_bit;
        g.x1[at] = box.x1 ^ top_bit, g.y1[at] = box.y1 ^ top_bit;
        g.run[at] = static_cast<std::uint16_t>(run + 1);
        g.triangle[at] = static_cast<std::uint16_t>(triangle | earlier);
    }

    Buffer<Box> boxes_;
    Buffer<std::uint32_t> runs_;
    Buffer<Edges> edges_;
    Buffer<Cells> places_;
    std::vector<Cell> cells_;
    Buffer<Group> lists_;
};

// Splits triangles into runs that do not cover each other, for draws that read what was there before. Each triangle goes into
// the first run after all those it covers, so things that lie side by side share their runs: a text with eight layers for each
// letter needs eight runs and not eight for each letter, as long as the letters do not touch. `indices` gets the order of the
// runs. That changes nothing between triangles that cover each other: they stay in the order of the draw.
//
// Every run copies the rectangle that it covers. The copies of one draw end at the size of `most_copied` pictures, and the rest
// is one run: a wrong pixel there is better than a picture that takes seconds.
[[nodiscard]] inline std::vector<std::pair<std::uint32_t, std::uint32_t>> split_into_runs(Layers& layers, std::span<const Vertex> vertices, std::vector<std::uint32_t>& indices) {
    constexpr std::size_t most_runs = 1024;
    constexpr std::int64_t most_copied = 64, picture = 512 * 448 * 256; // in sixteenths of a pixel, both ways
    const std::size_t count = layers.make(vertices, indices);
    if (count == 1) return {{0, static_cast<std::uint32_t>(indices.size())}};

    const auto placed = layers.boxes();
    const auto run_number = layers.runs();
    struct Run {
        std::int64_t x0 = 0xFFFF, y0 = 0xFFFF, x1 = 0, y1 = 0;
        std::uint32_t first = 0, size = 0;
    };
    std::vector<Run> found(count);
    for (std::size_t i = 0; i < placed.size(); ++i) {
        const auto& p = placed[i];
        auto& r = found[run_number[i]];
        r.x0 = std::min<std::int64_t>(r.x0, p.x0), r.y0 = std::min<std::int64_t>(r.y0, p.y0), r.x1 = std::max<std::int64_t>(r.x1, p.x1), r.y1 = std::max<std::int64_t>(r.y1, p.y1);
    }
    std::size_t kept = 0;
    for (std::int64_t copied = 0; kept < std::min(count, most_runs) && copied < most_copied * picture; ++kept)
        copied += (found[kept].x1 - found[kept].x0) * (found[kept].y1 - found[kept].y0);
    const auto run_of = [&](std::size_t i) -> Run& { return found[std::min<std::size_t>(run_number[i], kept - 1)]; };
    for (std::size_t i = 0; i < placed.size(); ++i) run_of(i).size += 3;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    std::uint32_t first = 0;
    for (std::size_t r = 0; r < kept; ++r) {
        runs.emplace_back(first, found[r].size);
        found[r].first = std::exchange(first, first + found[r].size);
    }
    const auto before = indices;
    for (std::size_t i = 0; i < placed.size(); ++i) {
        auto& to = run_of(i).first;
        for (std::size_t k = 0; k < 3; ++k) indices[to++] = before[i * 3 + k];
    }
    return runs;
}

} // namespace renderer::d3d11
