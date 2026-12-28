// The triangles of a draw, the pixels they cover and the texels that can reach those pixels.
#pragma once

#include "state.h"

#include <cstdint>
#include <span>
#include <vector>

namespace renderer::d3d11 {

struct PixelRect { // in pixels of the game; x1 and y1 are the first ones outside
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    [[nodiscard]] bool empty() const { return x0 >= x1 || y0 >= y1; }
    [[nodiscard]] bool contains(const PixelRect& r) const { return x0 <= r.x0 && y0 <= r.y0 && x1 >= r.x1 && y1 >= r.y1; }
};
[[nodiscard]] PixelRect intersection(const PixelRect& a, const PixelRect& b);
[[nodiscard]] PixelRect bounds(const PixelRect& a, const PixelRect& b);
[[nodiscard]] PixelRect bounds_of(std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, const State& s);

// Points, lines and sprites as triangles. Corners of rectangles come as left upper, right upper, left lower, right lower.
class Shapes {
public:
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;

    void make(const Draw& d);

private:
    void quad(const Vertex (&corner)[4]);
    static std::uint16_t at(int sixteenths);
    void sprite(Vertex a, Vertex b);
    void square(const Vertex& v);
    void line(Vertex a, Vertex b, bool smooth);
};

struct Reach {
    PixelRect texels;
    // One sprite that is not enlarged, and the texture does not begin again in it: no pixel of the game reads anything beside
    // its texels. At a higher factor the outermost pixels would mix a neighbour in, so they have to be kept inside.
    bool inside_u = false, inside_v = false;
};
[[nodiscard]] Reach reach(const Texture& t, std::span<const Vertex> vertices, bool sprites, bool filtering = true);
[[nodiscard]] bool only_mixed_in(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, bool across, int texel);

} // namespace renderer::d3d11
