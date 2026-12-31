// The optional correction of Kei's jacket (game/vu/jacket.h), with made-up poses and strips.
#include "check.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "ee.h"
#include "jacket.h"

namespace {

using namespace vu;

// A raised thigh alone must not move the other leg, upper body or back.
void poses() {
    Jacket jacket;
    const v4 up{0, 1, 0, 0}, front{0, 0, 1, 0};
    jacket.waist_up = up;
    jacket.left = Jacket::lift(front, up, front);
    jacket.right = Jacket::lift(v4{0, -1, 0, 0}, up, front);
    const auto amount = [&](float u, float v) {
        const v4 d = jacket.shift(v4{u, v, 0, 0}, zero());
        return Jacket::dot(d, d);
    };
    CHECK(amount(0.05f, 0.99f) > 0);
    CHECK(amount(0.05f, 0.8f) < amount(0.05f, 0.99f));
    CHECK(amount(0.95f, 0.99f) == 0);
    CHECK(amount(0.05f, 0.4f) == 0);
    CHECK(amount(0.5f, 0.99f) == 0);
    jacket.left = Jacket::lift(zero(), up, front);
    CHECK(amount(0.05f, 0.99f) == 0);
}

// At the front hem the raised thigh should have 1.5 model units of clearance.
// Measure along its normal. Only part of an upward fold clears a sloping thigh.
void hem_contact() {
    const v4 up{0, 1, 0, 0}, front{0, 0, 1, 0};
    for (const bool left : {false, true}) {
        Jacket jacket;
        jacket.waist_up = up;
        const v4 hip{left ? 1.0f : -1.0f, 10, 7, 1};
        (left ? jacket.left_hip : jacket.right_hip) = hip;
        auto& normal = left ? jacket.left : jacket.right;
        const v4 edge{left ? 0.05f : 0.95f, 0.99f, 0, 0};
        const auto clearance = [&](v4 world) {
            return Jacket::dot(normal, sub(add(world, jacket.shift(edge, world)), hip));
        };
        normal = Jacket::lift(sub(front, up), up, front);
        CHECK(clearance(add(hip, sub(front, up))) >= 1.4999f);
        normal = Jacket::lift(front, up, front);
        CHECK(clearance(sub(hip, up)) >= 1.4999f);
        // A hem already above the raised knee retains the original upward fold.
        const v4 clear = jacket.shift(edge, add(hip, mul(up, all(2.0f))));
        CHECK(clear[X] == 0 && clear[Y] == 0.75f && clear[Z] == 0);
        const v4 deep = jacket.shift(edge, sub(hip, mul(up, all(10.0f))));
        CHECK(Jacket::dot(deep, deep) <= 2.5f * 2.5f);
    }
}

struct Strip {
    std::vector<int> corners;
    int vertices = 80;
};
constexpr int right_cuff = 0, left_cuff = 8, left_waist = 17, right_waist = 19, collar = 31;

// The 48 strips in the order of the outfit, as far as the correction looks at them.
std::vector<Strip> outfit() {
    const auto strip = [](std::vector<int> corners, std::size_t count) {
        corners.resize(count, corners.back());
        return Strip{corners};
    };
    std::vector<Strip> strips(Jacket::end, strip({2, 3, 4}, 12));
    constexpr int jeans[]{59, 39, 76, 32, 42, 66, 20, 3, 56, 37, 76, 30, 39, 63, 2, 44, 48, 10, 49, 12, 40, 75, 68, 9, 60, 30, 38, 24, 53, 17, 15};
    for (unsigned i = 0; i < collar; ++i) strips[i].corners.front() = jeans[i];
    strips[right_cuff] = strip({59, 64, 69, 75}, 20);
    strips[left_cuff] = strip({56, 61, 66}, 20);
    strips[left_waist] = strip({10, 20, 17, 5}, 20);
    strips[right_waist] = strip({12, 25, 14, 6}, 20);
    strips[collar] = strip({27, 17, 14}, 6);
    constexpr int first[]{20, 30, 56, 79, 44, 3, 23, 46, 1, 37, 12, 44, 0, 5, 0, 0};
    for (unsigned i = 0; i < Jacket::end - Jacket::first_panel; ++i) strips[Jacket::first_panel + i] = strip({first[i], 7, 8}, 10);
    strips[Jacket::first_panel] = strip({20, 6, 0, 8, 2, 4}, 20);
    return strips;
}

constexpr int positions = 100; // of the vertices, in the data memory; the indices are at 0

// Kei stands upright, looks along z and has raised the right knee.
v4 vertex(int number) {
    switch (number) {
    case 2: return v4{0, 13, -0.5f, 1};                           // shoulder seam
    case 4: return v4{-0.6f, 13, -0.5f, 1};
    case 59: case 64: case 69: case 75: return v4{-1, 10, 3, 1}; // right knee
    case 56: case 61: case 66: return v4{1, 7, 0, 1};            // left knee
    case 5: return v4{1, 10, 0, 1};                              // left hip
    case 6: return v4{-1, 10, 0, 1};                             // right hip
    case 27: return v4{0, 15, 0, 1};                             // collar
    default: return v4{9, 9, 9, 1};
    }
}

// Which of the strips were moved
std::vector<unsigned> moved(Jacket& jacket, const std::vector<Strip>& strips) {
    Memory memory{};
    const Data data{memory};
    const Matrix place{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {5, 0, 0, 1}}; // he stands at x = 5
    std::vector<unsigned> found;
    for (unsigned i = 0; i < strips.size(); ++i) {
        const auto& [corners, vertices] = strips[i];
        const int count = static_cast<int>(corners.size());
        for (int k = 0; k < count; ++k) data.set_integer(k, X, corners[static_cast<std::size_t>(k)] | (k < 2 ? 0x8000 : 0)); // the bit says "draws nothing"
        for (int v = 0; v < 80; ++v) data.set(positions + v, vertex(v));
        if (jacket.next(data, vertices, count, 0, positions, place) == Jacket::Part::jacket) found.push_back(i);
    }
    return found;
}

std::vector<unsigned> panels(unsigned count = Jacket::end - Jacket::first_panel, unsigned later = 0) {
    std::vector<unsigned> all;
    for (unsigned i = 0; i < count; ++i) all.push_back(Jacket::first_panel + later + i);
    return all;
}

bool near(v4 a, float x, float y, float z) { return std::abs(a[0] - x) + std::abs(a[1] - y) + std::abs(a[2] - z) < 1e-4f; }

void whole_outfit() {
    Jacket jacket;
    const auto strips = outfit();
    CHECK(moved(jacket, strips) == panels());
    CHECK(near(jacket.right_hip, 4, 10, 0) && near(jacket.left_hip, 6, 10, 0)); // where he stands
    CHECK(near(jacket.waist_up, 0, 1, 0));
    CHECK(near(jacket.right, 0, 1, 0)); // away from the raised thigh
    CHECK(near(jacket.left, 0, 0, 0));  // this leg is not raised
    // Other models before and behind it
    auto among_others = strips;
    among_others.insert(among_others.begin(), 5, strips[1]);
    among_others.insert(among_others.end(), 40, strips[Jacket::first_panel]);
    CHECK(moved(jacket, among_others) == panels(16, 5));
}

void other_strips() {
    const auto strips = outfit();
    const Strip foreign{{70, 71, 72}, 80};
    // One of those that are looked at is another one: nothing is moved.
    for (const int place : {right_cuff, left_cuff, left_waist, right_waist, collar}) {
        auto other = strips;
        other[static_cast<std::size_t>(place)] = foreign;
        Jacket jacket;
        CHECK(moved(jacket, other).empty());
        CHECK(moved(jacket, strips) == panels()); // and the next model counts from the beginning
    }
    // One too many or one too few, wherever it is before the panels: what comes later is not in its place.
    for (int place = 1; place <= collar; ++place) {
        auto more = strips, less = strips;
        more.insert(more.begin() + place, foreign), less.erase(less.begin() + place);
        Jacket a, b;
        CHECK(moved(a, more).empty() && moved(b, less).empty());
    }
    // In place of a panel: the ones behind it are left alone, even if they fit.
    auto broken = strips;
    broken[Jacket::first_panel + 5] = foreign;
    Jacket jacket;
    CHECK(moved(jacket, broken) == panels(5));
    // A foreign strip between the waistband and collar ends the correction too.
    auto changed = strips;
    changed[20] = {{70, 71, 72}, 80};
    CHECK(moved(jacket, changed).empty());
    // A model with another number of vertices
    auto smaller = strips;
    for (auto& strip : smaller) strip.vertices = 60;
    CHECK(moved(jacket, smaller).empty());
}

// The strips of the undershirt from the waist to the collar, by their first corners
std::vector<Strip> trunk() {
    std::vector<Strip> strips;
    for (const auto& first : {std::array{31, 30, 25, 20}, {2, 1, 3, 20}, {1, 0, 2, 11}, {65, 66, 67, 20},
                              {16, 11, 14, 20}, {53, 54, 58, 20}, {61, 49, 47, 20}, {40, 50, 48, 7},
                              {60, 54, 45, 20}, {58, 62, 57, 20}, {3, 0, 4, 20}, {65, 63, 66, 20},
                              {8, 9, 14, 20}, {52, 57, 45, 20}, {55, 59, 53, 7}}) {
        strips.push_back({{first[0], first[1], first[2], 24}});
        for (int i = 4; i < first[3]; ++i) strips.back().corners.push_back(i);
    }
    return strips;
}

unsigned shirts(Jacket& jacket, const std::vector<Strip>& strips) {
    Memory memory{};
    const Data data{memory};
    unsigned found = 0;
    for (const auto& strip : strips) {
        const int count = static_cast<int>(strip.corners.size());
        for (int k = 0; k < count; ++k) data.set_integer(k, X, strip.corners[static_cast<std::size_t>(k)] | (k < 2 ? 0x8000 : 0));
        found += jacket.next(data, strip.vertices, count, 0, positions, Matrix{}) == Jacket::Part::undershirt;
    }
    return found;
}

void undershirt_strips() {
    const auto strips = trunk();
    const Strip foreign{{70, 71, 72, 73}};
    Jacket jacket;
    CHECK(shirts(jacket, {strips[8], strips[9]}) == 0);
    CHECK(shirts(jacket, strips) == strips.size());
    CHECK(shirts(jacket, {foreign}) == 0);
    CHECK(shirts(jacket, strips) == strips.size()); // the next picture
    CHECK(shirts(jacket, {strips[1], strips[2], strips[7]}) == 0); // only from the first one on
    CHECK(shirts(jacket, {strips[0], strips[1], foreign, strips[2], strips[3]}) == 2);
    auto interrupted = strips;
    interrupted[9] = foreign;
    CHECK(shirts(jacket, interrupted) == 9);
    CHECK(shirts(jacket, {{{31, 30}}}) == 0);
    CHECK(shirts(jacket, {{{31, 30, 25, 24}}}) == 0);
    auto lookalike = strips;
    lookalike.front().corners[3] = 23;
    CHECK(shirts(jacket, lookalike) == 0);
    // The jacket is found behind it as before.
    CHECK(moved(jacket, outfit()) == panels());
}

// Keep all three layers below the hem together. Leave the front opening and cuffs alone.
void undershirt_places() {
    using Part = Jacket::Part;
    const float waist = Jacket::behind(Part::jeans, v4{0.5f, 0.2f, 0, 0});
    CHECK(waist == 1.2f);
    CHECK(Jacket::behind(Part::undershirt, v4{0.057f, 0.757f, 0, 0}) == 0);
    CHECK(Jacket::behind(Part::undershirt, v4{0.45f, 0.757f, 0, 0}) == waist);
    // The upper back passes through the number on a turn. The opening reaches lower at the front.
    const auto back = [](float v) { return Jacket::behind(Part::undershirt, v4{0.4f, v, 0, 0}); };
    CHECK(back(0.24f) == 0);
    CHECK(back(0.28f) > 0 && back(0.28f) < waist);
    CHECK(back(0.38f) == waist);
    CHECK(Jacket::behind(Part::undershirt, v4{0.11f, 0.34f, 0, 0}) == 0);
    CHECK(Jacket::behind(Part::undershirt, v4{0.11f, 0.42f, 0, 0}) == waist);
    CHECK(Jacket::behind(Part::undershirt, v4{0.043f, 0.866f, 0, 0}) == waist);
    CHECK(Jacket::behind(Part::undershirt, v4{0.453f, 0.98f, 0, 0}) == waist / 2);
    CHECK(Jacket::behind(Part::jeans, v4{0.5f, 0.88f, 0, 0}) == 0);
    CHECK(Jacket::behind(Part::jeans, v4{0.5f, 0.70f, 0, 0}) == 0);
    CHECK(std::abs(Jacket::behind(Part::jeans, v4{0.5f, 0.525f, 0, 0}) - waist / 2) < 1e-5f);
}

// One strip through the program itself: the words that go out for each corner
using Corners = std::vector<std::array<std::int32_t, 16>>;
Corners drawn(const Strip& strip, float size, bool clip, Jacket* jacket) {
    constexpr int top = 100, coordinates = 40, colors = 60, numbers = 80;
    Memory memory{};
    const Data data{memory};
    const v4 registers = (v4)ee_u4{0, 0x40000000, 0x412, 0};
    data.set_integer(top, X, 988); // draw
    data.set(top + 1, registers);
    data.set(1012, registers);
    data.set_integer(1023, X, 0x8000); // an empty packet
    data.set_integer(1023, Z, 300), data.set_integer(1023, W, 400);
    data.set(1013, all(1.0f)); // colours as they are
    // The camera looks along z from (0, 0, -10). All its numbers may be larger by any factor: the picture stays the same.
    const Matrix camera{v4{2 * size, 0, 0, 0}, v4{0, 2 * size, 0, 0}, v4{0, 0, 1.01f * size, size}, v4{0, 0, 8.09f * size, 10 * size}};
    for (int i = 0; i < 4; ++i) data.set(998 + i, i == 0 ? camera.x : i == 1 ? camera.y : i == 2 ? camera.z : camera.w);
    data.set(978, v4{1, 0, 0, 0}), data.set(979, v4{0, 1, 0, 0}), data.set(980, v4{0, 0, 1, 0}), data.set(981, v4{0, 0, 0, 1});
    data.set(1002, v4{1000, 1000, -100000, 1}), data.set(1003, v4{2048, 2048, 100000, 0});
    const int n = static_cast<int>(strip.corners.size());
    data.set_integer(1011, Y, clip ? 0x8000 : 0), data.set_integer(1011, W, 80);
    data.set_integer(1018, X, coordinates), data.set_integer(1018, Y, colors), data.set_integer(1018, Z, numbers), data.set_integer(1018, W, n);
    for (int i = 0; i < n; ++i) {
        const int number = strip.corners[static_cast<std::size_t>(i)];
        const v4 place{0.3f * static_cast<float>(i % 3) - 0.3f, 0.2f * static_cast<float>(i), static_cast<float>(i), 1};
        data.set(476 + number, place);
        data.set(636 + number, transform(camera, place));
        data.set(716 + number, all(0.5f)); // light
        data.set(top + coordinates + i, v4{i == 3 ? 0.057f : 0.3f, i == 4 ? 0.9f : 0.38f, 1, 0});
        data.set(top + colors + i, all(100.0f));
        data.set_integer(top + numbers + i, X, number | (i < 2 ? 0x8000 : 0));
    }
    Corners sent;
    const auto keep = [](void* context, const void* bytes, uint32_t size_bytes) {
        std::int32_t words[4];
        CHECK(size_bytes >= sizeof words);
        std::memcpy(words, bytes, sizeof words);
        CHECK(16u + 64u * (words[0] & 0x7fff) <= size_bytes);
        for (int i = 0; i < (words[0] & 0x7fff); ++i) {
            std::array<std::int32_t, 16> corner;
            std::memcpy(corner.data(), static_cast<const char*>(bytes) + 16 + 64 * i, sizeof corner);
            static_cast<Corners*>(context)->push_back(corner);
        }
    };
    vu1_model(memory, {&sent, keep, jacket, false}, top, true);
    return sent;
}

void undershirt_depth() {
    for (const bool jeans : {false, true}) for (const bool clip : {false, true}) for (const float size : {1.0f, 7.0f}) {
        Strip strip = trunk()[0];
        if (jeans) strip = {{59, 64, 69, 75, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19}};
        Jacket jacket;
        const Corners usual = drawn(strip, size, clip, nullptr), given_way = drawn(strip, size, clip, &jacket);
        CHECK(usual.size() == strip.corners.size() && given_way.size() == usual.size());
        for (std::size_t i = 0; i < usual.size(); ++i) {
            constexpr std::size_t depth = 4 * 3 + 2, copy = 2; // the third number of the fourth word. The graphics unit reads only the fog of the first word
            for (std::size_t k = 0; k < usual[i].size(); ++k) CHECK(k == depth || k == copy || usual[i][k] == given_way[i][k]);
            const auto shown = [](float away) { return (100000 - 100000 * (1.01f - 2.01f / away)) * 16; };
            // Corner 3 is in the shirt opening, 4 is the loose loop on the shirt and the cuff on the jeans.
            const float away = 10 + static_cast<float>(i);
            const float offset = i == 4 ? (jeans ? 0.0f : 0.6f) : (i == 3 && !jeans ? 0.0f : 1.2f);
            const float expected = shown(away + offset);
            CHECK(std::abs(static_cast<float>(given_way[i][depth]) - expected) < 40);
            CHECK(std::abs(static_cast<float>(usual[i][depth]) - shown(away)) < 40);
        }
    }
    // Another strip is not touched.
    Jacket jacket;
    const Strip other{{30, 31, 25, 24, 23}};
    CHECK(drawn(other, 1, false, nullptr) == drawn(other, 1, false, &jacket));
}

} // namespace

int main() {
    poses();
    hem_contact();
    whole_outfit();
    other_strips();
    undershirt_strips();
    undershirt_places();
    undershirt_depth();
}
