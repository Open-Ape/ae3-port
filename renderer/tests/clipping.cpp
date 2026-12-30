// What the model renderer clips by itself in a picture between two steps of the game (vu::Output::moved). The game decides that for each part
// and for the camera of the step. A quarter of a step earlier the same part can be partly behind the camera.
#include "check.h"

#include <algorithm>
#include <cstring>
#include <vector>
#include "ee.h"
#include "vu1_common.h"

namespace {

using namespace vu;

constexpr int top = 100, packets[]{300, 400}, draw = 988, quad = 1920;
constexpr int width = 1000; // of half the picture, on the screen, whose middle is at 2048

struct Vertex { int x, y; bool hidden; };
using Packet = std::vector<Vertex>;

// Runs one command and gives the packets that have vertices.
std::vector<Packet> run(Memory& memory, bool moved) {
    std::vector<Packet> sent;
    const auto keep = [](void* context, const void* bytes, uint32_t size) {
        std::vector<int32_t> words(size / 4);
        std::memcpy(words.data(), bytes, size);
        Packet packet;
        for (int i = 0; i < (words[0] & 0x7FFF); ++i) {
            const auto* place = &words[static_cast<std::size_t>(4 * (1 + 4 * i + 3))];
            packet.push_back({place[0] / 16 - 2048, place[1] / 16 - 2048, (place[3] & 0x8000) != 0});
        }
        if (!packet.empty()) static_cast<std::vector<Packet>*>(context)->push_back(packet);
    };
    vu1_model(memory, {&sent, keep, nullptr, moved}, top, true);
    return sent;
}

void prepare(const Data& data, int command) {
    data.set_integer(top, X, command);
    data.set_integer(1023, X, 0x8000); // an empty packet
    data.set_integer(1023, Z, packets[0]);
    data.set_integer(1023, W, packets[1]);
    data.set(1016, zero());    // no fog
    data.set(1013, all(1.0f)); // colours as they are
}

const v4 four_registers = (v4)ee_u4{0, 0x40000000, 0x412, 0};

Memory strip(const std::vector<v4>& corners, bool clip) {
    Memory memory{};
    const Data data{memory};
    prepare(data, draw);
    data.set(top + 1, four_registers);
    data.set(1012, four_registers);
    data.set(1002, v4{width, width, width, 1}); // to the screen
    data.set(1003, v4{2048, 2048, 2048, 0});
    const int n = static_cast<int>(corners.size());
    data.set_integer(1011, Y, clip ? 0x8000 : 0);
    data.set_integer(1011, W, n);
    data.set_integer(1018, X, 40), data.set_integer(1018, Y, 60), data.set_integer(1018, Z, 80), data.set_integer(1018, W, n);
    for (int i = 0; i < n; ++i) {
        data.set(636 + i, corners[static_cast<std::size_t>(i)]);
        data.set(716 + i, all(1.0f)); // light
        data.set(top + 40 + i, v4{0, 0, 1, 0});
        data.set(top + 60 + i, all(100.0f));
        data.set_integer(top + 80 + i, X, i | (i < 2 ? 0x8000 : 0)); // the bit says "draws nothing"
    }
    return memory;
}

bool inside(const Packet& packet) {
    return std::ranges::all_of(packet, [](const Vertex& v) { return std::abs(v.x) <= width && std::abs(v.y) <= width; });
}
unsigned drawn(const Packet& packet) { return static_cast<unsigned>(std::ranges::count_if(packet, [](const Vertex& v) { return !v.hidden; })); }

const v4 left{-0.5f, 0, 0.5f, 1}, right{0.5f, 0, 0.5f, 1}, up{0, 0.5f, 0.5f, 1}, down{0.25f, -0.5f, 0.5f, 1};
const v4 behind{0.25f, -0.5f, -0.6f, -0.5f}, far_to_the_side{9, -0.5f, 0.5f, 1};

void strips() {
    // All of it in the picture: the same with and without looking
    auto a = strip({left, up, right, down}, false), b = a;
    const auto usual = run(a, false), looked = run(b, true);
    CHECK(usual.size() == 1 && drawn(usual[0]) == 2 && inside(usual[0]));
    CHECK(looked.size() == 1 && !std::memcmp(&a, &b, sizeof a));

    for (const v4 corner : {behind, far_to_the_side}) {
        const std::vector<v4> corners{left, up, right, corner};
        // The game takes the part as it has decided
        auto as_told = strip(corners, false);
        const auto wrong = run(as_told, false);
        CHECK(wrong.size() == 1 && drawn(wrong[0]) == 2);
        // In between it is clipped, exactly as if the game had asked for it
        auto moved = strip(corners, false), asked = strip(corners, true);
        const auto cut = run(moved, true), same = run(asked, false);
        CHECK(cut.size() == 2 && same.size() == 2);
        CHECK(inside(cut[0]) && cut[0].size() >= 3);  // the rest of the triangle that reaches out
        CHECK(drawn(cut[1]) == 1 && cut[1][3].hidden); // and the strip without it
        for (std::size_t i = 0; i < 2; ++i)
            CHECK(std::ranges::equal(cut[i], same[i], [](const Vertex& x, const Vertex& y) { return x.x == y.x && x.y == y.y && x.hidden == y.hidden; }));
    }

    // Now all of it is behind the camera: nothing is left
    auto gone = strip({behind, behind, behind, behind}, false);
    for (const auto& packet : run(gone, true)) CHECK(drawn(packet) == 0);

    // Behind the eye, a corner can still pass the console's test against |w| on all three axes.
    // This includes parts for which the game already asked for clipping.
    const v4 back_left{-0.25f, 0, 0.1f, -0.5f}, back_right{0.25f, 0, 0.1f, -0.5f}, back_up{0, 0.25f, 0.1f, -0.5f};
    for (bool clip : {false, true}) {
        auto original = strip({back_left, back_up, back_right}, clip), moved = original;
        const auto unchanged = run(original, false);
        CHECK(unchanged.size() == 1 && drawn(unchanged[0]) == 1);
        for (const auto& packet : run(moved, true)) CHECK(drawn(packet) == 0);

        auto crossing = strip({left, right, back_up}, clip);
        const auto cut = run(crossing, true);
        CHECK(cut.size() == 2 && cut[0].size() == 4 && inside(cut[0]));
        CHECK(drawn(cut[1]) == 0);

        // A corner exactly at the eye has no place on the screen. The next triangle in the strip still draws.
        auto at_eye = strip({zero(), left, up, right}, clip);
        const auto other = run(at_eye, true);
        CHECK(other.size() == 1 && drawn(other[0]) == 1 && other[0][2].hidden && !other[0][3].hidden);
    }
}

void quads() {
    const auto picture = [](v4 last) {
        Memory memory{};
        const Data data{memory};
        prepare(data, quad);
        data.set(1012, four_registers);
        for (int i = 0; i < 4; ++i) { // to the screen: the depth stays as the divisor
            v4 column = zero();
            column[i] = i < 2 ? width : 1.0f;
            data.set(994 + i, column);
        }
        const v4 corners[4]{{0, 0, 0, 1}, {0, 2, 0, 1}, {2, 2, 0, 1}, last};
        for (int i = 0; i < 4; ++i) data.set(top + 2 + i, corners[i]);
        return memory;
    };
    auto whole = picture(v4{2, 0, 0, 1}), reaching = picture(v4{2, 0, 0, -0.5f}), again = reaching;
    CHECK(run(whole, true).size() == 1);
    CHECK(run(reaching, false).size() == 1);
    CHECK(run(again, true).empty());
}

} // namespace

int main() {
    strips();
    quads();
}
