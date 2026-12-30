// Kei's normal outfit has two faults that show from close by: a raised knee comes through the front of his jacket, and his dark
// undershirt through its sides and back. An option of the port helps against both, off by default. It works only on the outgoing picture:
// the game's joint simulation and the positions that it reads back stay exactly as they were.
#pragma once

#include "vu1_common.h"
#include <cmath>

namespace vu {

struct Jacket {
    enum class Part { other, undershirt, jeans, jacket };

    v4 right_knee{}, left_knee{}, right_hip{}, left_hip{};
    v4 right{}, left{};
    v4 waist_up{};
    static constexpr unsigned first_panel = 32;
    static constexpr unsigned end = first_panel + 16;
    unsigned strip = end;
    static constexpr unsigned shirt_end = 15;
    unsigned shirt = shirt_end;

    static float dot(v4 a, v4 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static v4 unit(v4 a) {
        const float length = std::sqrt(dot(a, a));
        return length > 0.001f ? mul(a, all(1.0f / length)) : zero();
    }
    static float clamp(float a, float low, float high) { return a > high ? high : a > low ? a : low; }
    static float ramp(float a) { return clamp(a, 0.0f, 1.0f); }
    // Surface normal of the raised thigh in the plane of the torso.
    static v4 lift(v4 thigh, v4 up, v4 front) {
        const v4 direction = unit(thigh);
        const float bend = dot(direction, front);
        const v4 normal = unit(sub(mul(up, all(bend)), mul(front, all(dot(direction, up)))));
        return mul(normal, all(ramp(bend * 4.0f)));
    }

    // Keep the undershirt, belt loop and waist of the jeans together in depth. Otherwise the jeans show through the shirt.
    // The front opening is at u=0.06 on both halves of the shirt. The jeans fade back to their usual depth before the cuffs.
    static float behind(Part part, v4 uv) {
        constexpr float distance = 1.2f;
        if (part == Part::jeans) return distance * ramp((0.65f - uv[1]) / 0.25f);
        if (part != Part::undershirt) return 0;
        if (uv[1] <= 0.85f) {
            // A twist brings the upper back through the number. Fade the offset towards the collar.
            const float collar = 0.35f - 0.10f * ramp((uv[0] - 0.23f) / 0.12f);
            return distance * ramp((uv[1] - collar) / 0.06f) * ramp((uv[0] - 0.06f) / 0.03f);
        }
        // The loop hangs across the thigh. Its ends meet the waistband, but the middle needs less offset to stay visible.
        const float loose = ramp((uv[0] - 0.12f) / 0.15f) * ramp((0.93f - uv[0]) / 0.20f);
        return distance * (1.0f - 0.5f * loose);
    }

    // Follow the strips in draw order. A different costume or level of detail has different starting corners.
    Part next(Data data, int vertices, int count, int indices, int positions, const Matrix &object) {
        const auto index = [&](int i) { return data.integer(indices + i, X) & 0x7fff; };
        const auto matches = [&](int a, int b, int c) {
            return count >= 3 && index(0) == a && index(1) == b && index(2) == c;
        };
        // The last seven strips of the shirt run from the collar down to the back of the jacket.
        static constexpr struct { int length, a, b, c; } torso[shirt_end] = {
            {20, 31, 30, 25}, {20, 2, 1, 3}, {11, 1, 0, 2}, {20, 65, 66, 67},
            {20, 16, 11, 14}, {20, 53, 54, 58}, {20, 61, 49, 47}, {7, 40, 50, 48},
            {20, 60, 54, 45}, {20, 58, 62, 57}, {20, 3, 0, 4}, {20, 65, 63, 66},
            {20, 8, 9, 14}, {20, 52, 57, 45}, {7, 55, 59, 53}};
        if (count == torso[0].length && matches(torso[0].a, torso[0].b, torso[0].c) && index(3) == 24) {
            strip = end;
            shirt = 1;
            return Part::undershirt;
        }
        if (shirt < shirt_end) {
            const auto &s = torso[shirt++];
            if (count == s.length && matches(s.a, s.b, s.c)) return Part::undershirt;
            shirt = shirt_end;
        }

        // Jeans, collar, jacket panels and piping. Check each strip before changing it, including the strips between the two cuffs.
        if (vertices == 80 && count == 20 && matches(59, 64, 69) && index(3) == 75)
            strip = 0;
        if (strip >= end) return Part::other;
        static constexpr int first_index[] = {
            59, 39, 76, 32, 42, 66, 20, 3, 56, 37, 76, 30, 39, 63, 2, 44,
            48, 10, 49, 12, 40, 75, 68, 9, 60, 30, 38, 24, 53, 17, 15, 27,
            20, 30, 56, 79, 44, 3, 23, 46, 1, 37, 12, 44, 0, 5, 0, 0};
        static_assert(sizeof first_index / sizeof *first_index == end);
        if (count < 3 || index(0) != first_index[strip]) {
            strip = end;
            return Part::other;
        }
        const auto point = [&](int i) { return data[positions + index(i)]; };
        const auto cuff = [&] {
            v4 centre = zero();
            for (int i = 0; i < 20; ++i) centre = add(centre, point(i));
            return mul(centre, all(0.05f));
        };
        const unsigned current = strip++;
        switch (current) {
        case 0: right_knee = cuff(); return Part::jeans;
        case 8:
            if (count != 20 || !matches(56, 61, 66)) break;
            left_knee = cuff(); return Part::jeans;
        case 17:
            if (count != 20 || !matches(10, 20, 17)) break;
            left_hip = point(9); return Part::jeans;
        case 19:
            if (count != 20 || !matches(12, 25, 14)) break;
            right_hip = point(16); return Part::jeans;
        case 31: {
            if (vertices != 80 || !matches(27, 17, 14)) break;
            const v4 up = unit(sub(point(0), mul(add(left_hip, right_hip), all(0.5f))));
            const v4 front = unit(cross(sub(left_hip, right_hip), up));
            waist_up = turn(object, up);
            right = turn(object, lift(sub(right_knee, right_hip), up, front));
            left = turn(object, lift(sub(left_knee, left_hip), up, front));
            right_hip = add(turn(object, right_hip), object.w);
            left_hip = add(turn(object, left_hip), object.w);
            return Part::other;
        }
        default: return current < first_panel ? Part::jeans : Part::jacket;
        }
        strip = end;
        return Part::other;
    }
    // The front edges of the jacket are at opposite ends of the texture.
    // Fade towards the sides and waist so the upper seam stays fixed.
    v4 shift(v4 uv, v4 world) const {
        const float side = uv[0] < 0.5f ? uv[0] : 1.0f - uv[0];
        const v4 normal = uv[0] < 0.5f ? left : right;
        const v4 hip = uv[0] < 0.5f ? left_hip : right_hip;
        const float depth = 1.5f - dot(normal, sub(world, hip));
        const float weight = ramp((uv[1] - 0.54f) / 0.44f) * ramp((0.33f - side) / 0.15f);
        // Keep the usual drape where it already clears the thigh. Only the projection
        // of the upward fold onto the normal counts towards the missing clearance.
        // In a deep tuck give the push priority over the fold and limit their sum.
        constexpr float limit = 2.5f;
        const float tilt = ramp(dot(normal, waist_up));
        const float fold = tilt * clamp(limit - depth, 0.0f, 0.75f);
        const float drape = ramp(depth / 2.2f) * 1.35f;
        const float push = clamp(depth - tilt * fold, drape, limit - fold);
        return mul(add(mul(normal, all(push)), mul(waist_up, all(fold))), all(weight));
    }
};

} // namespace vu

