// The optional correction of Kei's jacket (game/vu/jacket.h), with made-up poses and strips.
#include "check.h"

#include <cmath>
#include <vector>
#include "ee.h"
#include "jacket.h"

namespace {

using namespace vu;

// The inactive leg, the upper body and the back must not move.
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

struct Strip {
    std::vector<int> corners;
    int vertices = 80;
};
constexpr int right_cuff = 0, left_cuff = 8, left_waist = 17, right_waist = 19, collar = 31;

// The 48 strips in the order of the outfit, as far as the correction looks at them. The others are any strip.
std::vector<Strip> outfit() {
    const auto strip = [](std::vector<int> corners, std::size_t count) {
        corners.resize(count, corners.back());
        return Strip{corners};
    };
    std::vector<Strip> strips(Jacket::end, strip({2, 3, 4}, 12));
    strips[right_cuff] = strip({59, 64, 69, 75}, 20);
    strips[left_cuff] = strip({56, 61, 66}, 20);
    strips[left_waist] = strip({10, 20, 17, 5}, 20);
    strips[right_waist] = strip({12, 25, 14, 6}, 20);
    strips[collar] = strip({27, 17, 14}, 6);
    constexpr int first[]{20, 30, 56, 79, 44, 3, 23, 46, 1, 37, 12, 44, 0, 5, 0, 0};
    for (unsigned i = 0; i < Jacket::end - Jacket::first_panel; ++i) strips[Jacket::first_panel + i] = strip({first[i], 7, 8}, 10);
    return strips;
}

constexpr int positions = 100; // of the vertices, in the data memory; the indices are at 0

// Kei stands upright, looks along z and has raised the right knee.
v4 vertex(int number) {
    switch (number) {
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
        if (jacket.panel(data, vertices, count, 0, positions, place)) found.push_back(i);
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
    CHECK(moved(jacket, strips) == panels()); // the next picture, with the same state

    // Other models before and behind it
    auto among_others = strips;
    among_others.insert(among_others.begin(), 5, strips[1]);
    among_others.insert(among_others.end(), 40, strips[Jacket::first_panel]);
    CHECK(moved(jacket, among_others) == panels(16, 5));
}

void other_strips() {
    const auto strips = outfit();
    const Strip foreign = strips[1];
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
    // Another strip in place of one that is only counted is not noticed. The comment in jacket.h says so.
    auto changed = strips;
    changed[20] = {{70, 71, 72}, 80};
    CHECK(moved(jacket, changed) == panels());
    // A model with another number of vertices
    auto smaller = strips;
    for (auto& strip : smaller) strip.vertices = 60;
    CHECK(moved(jacket, smaller).empty());
}

} // namespace

int main() {
    poses();
    whole_outfit();
    other_strips();
}
