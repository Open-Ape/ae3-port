#pragma once

#include "state.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

// Is the middle of a pixel on an edge of a triangle, or so near that Software takes it as inside? Software gives such a
// pixel to every triangle that touches it, the card and the GS only to one.
inline bool on_edge(const renderer::Draw& d, unsigned pixel_x, unsigned pixel_y) {
    if (d.kind != renderer::Kind::triangles) return false;
    const double x = pixel_x + 0.5 + (d.state.offset_x >> 4), y = pixel_y + 0.5 + (d.state.offset_y >> 4);
    for (std::size_t i = 0; i + 3 <= d.indices.size(); i += 3) {
        double px[3], py[3];
        for (int k = 0; k < 3; ++k) px[k] = d.vertices[d.indices[i + k]].x / 16.0, py[k] = d.vertices[d.indices[i + k]].y / 16.0;
        const double area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (area == 0) continue;
        double lowest = 1;
        for (int k = 0; k < 3; ++k) {
            const int a = (k + 1) % 3, b = (k + 2) % 3;
            lowest = std::min(lowest, ((px[a] - x) * (py[b] - y) - (px[b] - x) * (py[a] - y)) / area);
        }
        if (std::abs(lowest) < 1.2e-4) return true; // the limit of Software is 1e-4
        for (int k = 0; k < 3 && lowest > -0.1; ++k) { // or so near that its floats cannot tell
            const int a = (k + 1) % 3, b = (k + 2) % 3;
            const double across = ((px[a] - x) * (py[b] - y) - (px[b] - x) * (py[a] - y)) / std::hypot(px[b] - px[a], py[b] - py[a]);
            if (std::abs(across) < 0.004) return true;
        }
    }
    return false;
}

// Do two surfaces have the same depth in a pixel, as far as 20 of its highest bits tell? `before`: what was there.
inline bool same_depth(const renderer::Draw& d, unsigned pixel_x, unsigned pixel_y, double before) {
    if (d.kind != renderer::Kind::triangles || d.state.depth.test <= renderer::DepthTest::always) return false;
    const double x = pixel_x + 0.5 + (d.state.offset_x >> 4), y = pixel_y + 0.5 + (d.state.offset_y >> 4);
    std::vector<double> depths{before};
    for (std::size_t i = 0; i + 3 <= d.indices.size(); i += 3) {
        const renderer::Vertex* v[3];
        for (int k = 0; k < 3; ++k) v[k] = &d.vertices[d.indices[i + k]];
        const auto turn = [](double ax, double ay, double bx, double by) { return ax * by - bx * ay; };
        const double area = turn(v[1]->x - v[0]->x, v[1]->y - v[0]->y, v[2]->x - v[0]->x, v[2]->y - v[0]->y);
        if (area == 0) continue;
        double z = 0, lowest = 1;
        for (int k = 0; k < 3; ++k) {
            const auto &a = *v[(k + 1) % 3], &b = *v[(k + 2) % 3];
            const double part = turn(a.x - x * 16, a.y - y * 16, b.x - x * 16, b.y - y * 16) / area;
            z += part * v[k]->z, lowest = std::min(lowest, part);
        }
        if (lowest < -0.001) continue;
        for (const double other : depths) if (std::abs(z - other) <= 1 + z / (1 << 20)) return true;
        depths.push_back(z);
    }
    return false;
}

// Does a texel coordinate hit a whole sixteenth in this pixel? Software cuts it there, and the last bit of a float decides
// between two values: a step of 1/16 of a texel.
inline bool on_sixteenth(const renderer::Draw& d, unsigned pixel_x, unsigned pixel_y) {
    if (!d.state.texture.on || !d.state.texture.texel_coordinates) return false;
    if (d.kind == renderer::Kind::sprites) { // here it rounds, so halves are what is not clear
        for (std::size_t i = 0; i + 2 <= d.indices.size(); i += 2) {
            const auto &a = d.vertices[d.indices[i]], &b = d.vertices[d.indices[i + 1]];
            const auto unclear = [](int pixel, int first, int last, int from, int to) {
                if (first > last) std::swap(first, last);
                if (pixel < first || pixel >= std::max(last, first + 1)) return -1;
                const double at = from + (to - from) * (pixel - first + 0.5) / std::max(1, last - first);
                return std::abs(at - std::floor(at) - 0.5) < 0.02 ? 1 : 0;
            };
            const int across = unclear(int(pixel_x) + (d.state.offset_x >> 4), a.x >> 4, b.x >> 4, a.u, b.u);
            const int down = unclear(int(pixel_y) + (d.state.offset_y >> 4), a.y >> 4, b.y >> 4, a.v, b.v);
            if (across >= 0 && down >= 0 && across + down > 0) return true;
        }
        return false;
    }
    if (d.kind != renderer::Kind::triangles) return false;
    const double x = (pixel_x + 0.5 + (d.state.offset_x >> 4)) * 16, y = (pixel_y + 0.5 + (d.state.offset_y >> 4)) * 16;
    for (std::size_t i = 0; i + 3 <= d.indices.size(); i += 3) {
        const renderer::Vertex* v[3];
        for (int k = 0; k < 3; ++k) v[k] = &d.vertices[d.indices[i + k]];
        const auto turn = [](double ax, double ay, double bx, double by) { return ax * by - bx * ay; };
        const double area = turn(v[1]->x - v[0]->x, v[1]->y - v[0]->y, v[2]->x - v[0]->x, v[2]->y - v[0]->y);
        if (area == 0) continue;
        double at_u = 0, at_v = 0, lowest = 1;
        for (int k = 0; k < 3; ++k) {
            const auto &a = *v[(k + 1) % 3], &b = *v[(k + 2) % 3];
            const double part = turn(a.x - x, a.y - y, b.x - x, b.y - y) / area;
            at_u += part * v[k]->u, at_v += part * v[k]->v, lowest = std::min(lowest, part);
        }
        if (lowest < -0.001) continue;
        if (std::abs(at_u - std::round(at_u)) < 0.02 || std::abs(at_v - std::round(at_v)) < 0.02) return true;
    }
    return false;
}

inline std::string describe(const renderer::Draw& d) {
    using namespace renderer;
    static const char* const kinds[]{"points", "lines", "triangles", "sprites"};
    static const char* const colours[]{"Cs", "Cd", "0"};
    static const char* const factors[]{"As", "Ad", "fixed"};
    const auto& s = d.state;
    const auto& t = s.texture;
    char text[500];
    int n = std::snprintf(text, sizeof text, "%zu %s from %s to page 0x%03x format %02x keep %08x", d.indices.size() / corners(d.kind),
                          kinds[int(d.kind)], d.path == Path::program ? "a program" : "the list", s.frame.page, unsigned(s.frame.format), s.frame.keep);
    if (t.on)
        n += std::snprintf(text + n, sizeof text - n, ", texture block 0x%04x format %02x %ux%u %s %s combine %d alpha %d wrap %d %d", t.block,
                           unsigned(t.format), 1u << t.log2_width, 1u << t.log2_height, t.linear ? "linear" : "nearest",
                           t.texel_coordinates ? "UV" : "STQ", int(t.combine), t.use_alpha, int(t.u.mode), int(t.v.mode));
    if (s.blend.on)
        n += std::snprintf(text + n, sizeof text - n, ", (%s-%s)*%s%02x+%s", colours[int(s.blend.a)], colours[int(s.blend.b)],
                           factors[int(s.blend.factor)], s.blend.fixed, colours[int(s.blend.d)]);
    std::snprintf(text + n, sizeof text - n, "%s%s, alpha test %d %02x else %d, target test %d, depth test %d%s", s.smooth ? ", smooth" : "",
                  s.fog.on ? ", fog" : "", int(s.alpha_test.compare), s.alpha_test.reference, int(s.alpha_test.fail),
                  int(s.target_alpha_test), int(s.depth.test), s.depth.write ? " written" : "");
    return text;
}
