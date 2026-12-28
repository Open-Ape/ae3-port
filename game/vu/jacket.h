// The front of Kei's jacket in his normal outfit, which otherwise goes through his raised thigh. An option of the port, off by default.
// It works only on the outgoing picture: the game's joint simulation and the positions that it reads back stay exactly as they were.
#pragma once

#include "vu1_common.h"
#include <cmath>

namespace vu {

struct Jacket {
    v4 right_knee{}, left_knee{}, right_hip{}, left_hip{};
    v4 right{}, left{};
    v4 waist_up{};
    static constexpr unsigned first_panel = 32;
    static constexpr unsigned end = first_panel + 16;
    unsigned strip = end;

    static float dot(v4 a, v4 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static v4 unit(v4 a) {
        const float length = std::sqrt(dot(a, a));
        return length > 0.001f ? mul(a, all(1.0f / length)) : zero();
    }
    static float ramp(float a) { return a > 1 ? 1 : a > 0 ? a : 0; }
    // Surface normal of the raised thigh in the plane of the torso.
    static v4 lift(v4 thigh, v4 up, v4 front) {
        const v4 direction = unit(thigh);
        const float bend = dot(direction, front);
        const v4 normal = unit(sub(mul(up, all(bend)), mul(front, all(dot(direction, up)))));
        return mul(normal, all(ramp(bend * 4.0f)));
    }

    bool panel(Data data, int vertices, int count, int indices, int positions, const Matrix &object) {
        const auto index = [&](int i) { return data.integer(indices + i, X) & 0x7fff; };
        const auto matches = [&](int a, int b, int c) {
            return count >= 3 && index(0) == a && index(1) == b && index(2) == c;
        };
        // The jacket is found by the order of its 48 strips. Looked at are the two cuffs, the waistband on both sides and the collar (strips 0, 8, 17, 19
        // and 31), and the first corner of each of the 16 panels that are moved. The strips between them are only counted: one too many or
        // too few there is noticed at the next of these, another one in the place of one is not. Another costume or level of detail has other cuffs.
        if (vertices == 80 && count == 20 && matches(59, 64, 69) && index(3) == 75)
            strip = 0;
        if (strip >= end) return false;
        const auto point = [&](int i) { return data[positions + index(i)]; };
        const auto cuff = [&] {
            v4 centre = zero();
            for (int i = 0; i < 20; ++i) centre = add(centre, point(i));
            return mul(centre, all(0.05f));
        };
        const unsigned current = strip++;
        switch (current) {
        case 0: right_knee = cuff(); return false;
        case 8:
            if (count != 20 || !matches(56, 61, 66)) break;
            left_knee = cuff(); return false;
        case 17:
            if (count != 20 || !matches(10, 20, 17)) break;
            left_hip = point(9); return false;
        case 19:
            if (count != 20 || !matches(12, 25, 14)) break;
            right_hip = point(16); return false;
        case 31: {
            if (vertices != 80 || !matches(27, 17, 14)) break;
            const v4 up = unit(sub(point(0), mul(add(left_hip, right_hip), all(0.5f))));
            const v4 front = unit(cross(sub(left_hip, right_hip), up));
            waist_up = turn(object, up);
            right = turn(object, lift(sub(right_knee, right_hip), up, front));
            left = turn(object, lift(sub(left_knee, left_hip), up, front));
            right_hip = add(turn(object, right_hip), object.w);
            left_hip = add(turn(object, left_hip), object.w);
            return false;
        }
        default: {
            if (current < first_panel) return false;
            // Main panels, then their separately skinned piping. If another draw takes the place of one, nothing more is moved on this character.
            static constexpr int first_index[] = {20, 30, 56, 79, 44, 3, 23, 46, 1, 37, 12, 44, 0, 5, 0, 0};
            static_assert(sizeof first_index / sizeof *first_index == end - first_panel);
            if (count < 3 || index(0) != first_index[current - first_panel]) break;
            return true;
        }
        }
        strip = end;
        return false;
    }
    // The front edges of the jacket are at opposite ends of the texture.
    // Fade towards the sides and waist so the upper seam stays fixed.
    v4 shift(v4 uv, v4 world) const {
        const float side = uv[0] < 0.5f ? uv[0] : 1.0f - uv[0];
        const v4 normal = uv[0] < 0.5f ? left : right;
        const v4 hip = uv[0] < 0.5f ? left_hip : right_hip;
        const float depth = 1.5f - dot(normal, sub(world, hip));
        const float weight = ramp((uv[1] - 0.54f) / 0.44f) * ramp((0.33f - side) / 0.15f);
        // Soft contact in model units. Limit the displacement on a deep tuck.
        const v4 clearance = mul(normal, all(ramp(depth / 2.2f) * 1.35f));
        const v4 fold = mul(waist_up, all(ramp(dot(normal, waist_up)) * 0.75f));
        return mul(add(clearance, fold), all(weight));
    }
};

} // namespace vu

