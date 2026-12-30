#include "between.h"

#include "bytes.h"
#include "drawing_thread.h"
#include "jumps.h"
#include "shape_watch.h"
#include "kernel.h"
#include "list.h"
#include "log.h"
#include "vector_programs.h"

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

namespace ae3 {
namespace {

using Matrix = std::array<float, 16>;
constexpr Address attention = 0x2bdd28;
constexpr Address physical(Address a) { return a & 0x0fffffff; }

// A pointer into the renderer's work area has no identity beyond the current list.
// The model and the selected mesh and group live for the life of the object.
struct Key {
    Address view{}, model{}, mesh{}, shape{}, group{}, stream{};
    auto operator<=>(const Key &) const = default;
};
struct Camera {
    Matrix projection, pose;
    std::array<float, 40> block;
    std::array<float, 4> eye;
};
struct Mark {
    Key key;
    unsigned offset;
    unsigned rows;
};

// attentionMark_draw submits the same position twice, with different blend
// modes, and three camera axes scaled by the size of the sign.
constexpr Address sign_axes = 1, sign_position = 2;
struct View {
    Address lens;
    unsigned offset, eye;
    Camera camera;
};
struct Flare {
    Address lens;
    unsigned offset;
    std::size_t number;
};
struct Weather {
    unsigned offset;
    Matrix clip;
};
struct Spot {
    unsigned colour, size;
    std::array<std::uint16_t, 8> corners;
};
constexpr unsigned corners[] = {40, 64, 88, 112};

// Shots, sparks, dust, glows, trails and the spots below characters are strips that have a matrix of their own in the list.
constexpr Address effect_quad = 0x1691bc, draw_spot = 0x287f68; // GameEffectGraphics::drawQuad, shadow_drawSpot
struct Tail { // which quad of a trail's newest part
    Key key;
    unsigned pass{}, number{}, divisions{};
    float step{}; // how much of that part one step of the game is
    auto operator<=>(const Tail &) const = default;
};
struct TailQuad {
    Tail of;
    unsigned offset;
    std::array<float, 16> corners{};
};

using namespace DirectX;
// The game's columns are rows in DirectXMath, so products are written in
// reverse order. The stream has no alignment guarantee.
XMMATRIX matrix(const float *from)
{
    XMFLOAT4X4 m;
    std::memcpy(&m, from, sizeof m);
    return XMLoadFloat4x4(&m);
}

void store(float *to, FXMMATRIX m)
{
    XMFLOAT4X4 result;
    XMStoreFloat4x4(&result, m);
    std::memcpy(to, &result, sizeof result);
}

struct Motion {
    XMMATRIX stretch[2];
    XMVECTOR q[2], t[2];
    float split(const float *from, int i)
    {
        // A jump animation stretches the parent in one direction. Its child
        // bones then contain shear. Keep it in the local basis of the turn.
        auto m = matrix(from);
        t[i] = m.r[3];
        m.r[3] = XMMatrixIdentity().r[3];
        auto turn = XMMatrixIdentity();
        turn.r[0] = XMVector3Normalize(XMVectorSetW(m.r[0], 0));
        turn.r[2] = XMVector3Normalize(XMVector3Cross(turn.r[0], m.r[1]));
        turn.r[1] = XMVector3Cross(turn.r[2], turn.r[0]);
        q[i] = XMQuaternionRotationMatrix(turn);
        stretch[i] = m * XMMatrixTranspose(turn);
        return XMVectorGetZ(stretch[i].r[2]);
    }
    bool pair(const float *a, const float *b, float distance, float min_cos)
    {
        if (!(split(a, 0) * split(b, 1) > 0.000001f)) return false;
        const float dot = XMVectorGetX(XMVector4Dot(q[0], q[1]));
        return std::abs(dot) >= min_cos && XMVectorGetX(XMVector3LengthSq(t[0] - t[1])) <= distance * distance;
    }
    XMMATRIX at(float share) const
    {
        auto m = XMMatrixIdentity();
        for (int i = 0; i < 3; ++i) m.r[i] = XMVectorLerp(stretch[0].r[i], stretch[1].r[i], share);
        m *= XMMatrixRotationQuaternion(XMQuaternionSlerp(q[0], q[1], share));
        m.r[3] = XMVectorLerp(t[0], t[1], share);
        return m;
    }
};

bool continuous(const Camera &a, const Camera &b, Motion &move)
{
    if (!move.pair(a.pose.data(), b.pose.data(), 12.0f, 0.97f)) return false;
    for (int i : {0, 5}) {
        const auto ratio = a.projection[i] / b.projection[i];
        if (!(ratio > 0.75f && ratio < 1.33334f)) return false;
    }
    return true;
}

Camera camera_at(const Camera &a, const Camera &b, const Motion &move, float share)
{
    if (share == 0) return a;
    if (share == 1 || a.block == b.block) return b;
    Camera c = b;
    const auto pose = move.at(share);
    store(c.pose.data(), pose);
    for (int i : {0, 5, 8, 9, 10, 14}) {
        const float x = a.projection[i], y = b.projection[i];
        const bool angle = i == 0 || i == 5;
        if (x != y) c.projection[i] = angle ? 1 / std::tan(std::lerp(std::atan(1/x), std::atan(1/y), share)) : std::lerp(x, y, share);
    }
    const auto clip = XMMatrixInverse(nullptr, pose) * matrix(c.projection.data());
    auto *v = c.block.data();
    for (int i = 32; i < 40; ++i)
        v[i] = std::lerp(a.block[i], b.block[i], share);
    auto screen = XMMatrixScaling(v[32], v[33], v[34]);
    screen.r[3] = XMVectorSet(v[36], v[37], v[38], 1);
    store(v, clip * screen);
    store(v + 16, clip);
    for (int i = 0; i < 3; ++i) c.eye[i] = -c.pose[8+i];
    return c;
}

struct History {
    std::map<Address, Camera> views;
    std::map<Address, unsigned> uses;
    Address main = 0;
    bool follows(const History &last) const
    {
        if (!main || main != last.main) return false;
        Motion move;
        return continuous(last.views.at(main), views.at(main), move);
    }
    std::map<Address, std::vector<Spot>> spots;
    struct Block {
        std::size_t first, count;
    };
    std::map<Key, Block> blocks;
    std::vector<float> values;

    void add(const Mark &mark, const std::uint8_t *from)
    {
        const std::size_t count = 4 * mark.rows;
        const auto [it, fresh] = blocks.try_emplace(mark.key, values.size(), count);
        if (!fresh) {
            // One upload can be called many times. With two different results
            // for the same identity there is no unique partner.
            auto &old = it->second;
            if (old.count != count || std::memcmp(values.data() + old.first, from, count * 4)) old.count = 0;
            return;
        }
        values.resize(values.size() + count);
        std::memcpy(values.data() + it->second.first, from, count * 4);
    }
    const float *get(const Mark &m, const History *approach = nullptr) const
    {
        const auto it = blocks.find(m.key);
        if (it == blocks.end() && approach) return approach->get(m);
        return it == blocks.end() || it->second.count != m.rows * 4 ? nullptr : values.data() + it->second.first;
    }
};

bool transform(const float *a, const float *b, float share, std::uint8_t *out)
{
    Motion move;
    // During a fast swing the rim of the net travels over 15 units in a step.
    if (!move.pair(a, b, 30, 0.02f)) return false;
    if (share == 0 || share == 1) {
        std::memcpy(out, share == 0 ? a : b, 15*16);
        return true;
    }
    const auto m = move.at(share);
    float result[60];
    std::memcpy(result, b, sizeof result);
    store(result, m);
    store(result + 16, XMMatrixInverse(nullptr, m));
    XMMATRIX basis = XMMatrixIdentity();
    for (int i = 0; i < 3; ++i)
        basis.r[i] = XMVector3Normalize(m.r[i]);
    store(result + 32, basis);
    store(result + 44, XMMatrixTranspose(basis));
    std::memcpy(out, result, sizeof result);
    return true;
}

void skin_at(const float *a, const float *b, float share, std::uint8_t *out, unsigned rows, bool normals)
{
    if (share == 0 || share == 1) {
        std::memcpy(out, share == 0 ? a : b, rows * 16);
        return;
    }
    for (unsigned i = 0; i < rows; ++i) {
        XMFLOAT4 x, y;
        std::memcpy(&x, a + i * 4, 16);
        std::memcpy(&y, b + i * 4, 16);
        auto v = XMVectorLerp(XMLoadFloat4(&x), XMLoadFloat4(&y), share);
        if (normals) v = XMVector3Normalize(v);
        XMStoreFloat4(&y, v);
        std::memcpy(out + i * 16, &y, 12);
    }
}

// All references into the game and the worker's list pool end at collection.
// Re-enter only the renderer, with a fresh copy of its registers on each pass.
struct Snapshot {
    renderer::List list;
    renderer::Packets packets;
    renderer::VectorPrograms programs;
    renderer::ListData data;
    std::vector<View> views;
    std::vector<Mark> marks;
    std::vector<Weather> weather;
    std::vector<Flare> flares;
    std::vector<TailQuad> tails;
    std::shared_ptr<const History> previous, current;
    std::unique_ptr<History> approach;
    Snapshot(renderer::List &from, const renderer::ListData &source, const renderer::VectorPrograms &vu, renderer::Packets &gs,
             DrawingThread &drawing, std::shared_ptr<const History> before, std::shared_ptr<const History> after)
        : packets(drawing, gs), programs(vu, list.vu1_data(), packets), previous(std::move(before)), current(std::move(after))
    {
        list.vif = from.vif;
        std::ranges::copy(from.vu1_data(), list.vu1_data().begin());
        std::memcpy(data.stream.room(source.stream.size()), source.stream.data(), source.stream.size());
        data.stream.take(source.stream.size());
        data.scenery = source.scenery;
    }
    // Whether the camera has moved on since the step before, and not somewhere else
    bool goes_on(Address lens, std::map<Address, bool> &known) const
    {
        const auto [it, fresh] = known.try_emplace(lens);
        if (fresh) {
            const auto a = previous->views.find(lens), b = current->views.find(lens);
            Motion move;
            it->second = a != previous->views.end() && b != current->views.end() && continuous(a->second, b->second, move);
        }
        return it->second;
    }
    // A trail begins where its owner is now, and its newest part leads back to where that was a step ago, or a few. Between two steps the owner is on the way along
    // just this part, so a piece of it is not there yet. All that is needed stands in the list itself.
    void draw_tails(float share, std::map<Address, bool> &allowed)
    {
        std::map<std::pair<Key, unsigned>, std::vector<const TailQuad *>> trails;
        for (const auto &t : tails) {
            Key key = t.of.key;
            key.stream = 0;
            trails[{key, t.of.pass}].push_back(&t);
        }
        for (const auto &[name, quads] : trails) {
            const auto n = quads.size();
            if (!goes_on(name.first.view, allowed) || n != quads[0]->of.divisions) continue;
            std::vector<XMFLOAT4> c(2 * n + 2);
            bool whole = true;
            for (std::size_t k = 0; k < n; ++k) {
                whole = whole && quads[k]->of.number == k;
                if (!k) std::memcpy(c.data(), quads[0]->corners.data(), 32);
                std::memcpy(&c[2 * k + 2], quads[k]->corners.data() + 8, 32);
            }
            if (!whole) continue;
            const float front = (1 - share) * quads[0]->of.step;
            const auto at = [&](std::size_t k, std::size_t side) {
                const float u = std::lerp(front, 1.0f, static_cast<float>(k) / static_cast<float>(n)) * static_cast<float>(n);
                const auto i = std::min(static_cast<std::size_t>(u), n - 1);
                XMFLOAT4 v;
                XMStoreFloat4(&v, XMVectorLerp(XMLoadFloat4(&c[2 * i + side]), XMLoadFloat4(&c[2 * i + 2 + side]), u - static_cast<float>(i)));
                return v;
            };
            for (std::size_t k = 0; k < n; ++k) {
                const XMFLOAT4 v[4] = {at(k, 0), at(k, 1), at(k + 1, 0), at(k + 1, 1)};
                std::memcpy(data.stream.data() + quads[k]->offset, v, 64);
            }
        }
    }
    // The training floor has concentric rings. When the outer ring restarts
    // inside two expanding siblings, blending its radius sends it back across
    // the floor. Require a common center and identical axes apart from X/Z scale.
    bool ring_restart(const Mark &m, const float *a, const float *b) const
    {
        if (m.rows != 15 || !(a[0] > b[0] && b[0] > 0) || b[0] != b[5] || b[0] != b[10]) return false;
        const auto same_basis = [b](const float *p) {
            return p[0] == p[10] && std::equal(p + 1, p + 10, b + 1) && std::equal(p + 11, p + 16, b + 11);
        };
        if (!same_basis(a) || previous->get(m) != a) return false;
        const Key *first = nullptr;
        float low = 0, high = 0;
        for (const auto &other : marks) {
            const auto &k = other.key;
            if (k.stream || other.rows != 15 || k.view != m.key.view || k.model != m.key.model ||
                k.mesh != m.key.mesh || k.shape == m.key.shape || !k.shape) continue;
            const auto *x = previous->get(other), *y = current->get(other);
            if (x && y && b[0] < x[0] && x[0] < y[0] && y[0] < a[0] && same_basis(x) && same_basis(y)) {
                if (!first) {
                    first = &k;
                    low = x[0];
                    high = y[0];
                } else if (first->shape != k.shape && first->group != k.group && (y[0] < low || high < x[0])) {
                    return true;
                }
            }
        }
        return false;
    }

    void draw(renderer::Backend &target, float share, renderer::FigureMask &figures)
    {
        std::map<Address, bool> allowed;
        // Weather uses a separate view-projection upload. Identify its lens by
        // the actual coefficients, not the order of draws (there can be mirrors).
        for (const auto &w : weather) {
            auto *to = data.stream.data() + w.offset;
            for (const auto &[lens, camera] : current->views) {
                if (std::memcmp(w.clip.data(), camera.block.data() + 16, 64)) continue;
                const auto old = previous->views.find(lens);
                Motion move;
                if (old != previous->views.end() && continuous(old->second, camera, move)) {
                    const auto c = camera_at(old->second, camera, move, share);
                    std::memcpy(to, c.block.data() + 16, 64);
                }
                break;
            }
        }
        for (const auto &flare : flares) {
            const auto a = previous->spots.find(flare.lens), b = current->spots.find(flare.lens);
            if (a == previous->spots.end() || a->second.size() != 10 || b->second.size() != 10) continue;
            const auto x = previous->views.find(flare.lens), y = current->views.find(flare.lens);
            Motion move;
            if (x == previous->views.end() || y == current->views.end() || !continuous(x->second, y->second, move)) continue;
            const auto &from = a->second[flare.number], &to = b->second[flare.number];
            if (from.size != to.size || from.colour != to.colour) continue;
            for (unsigned i = 0; i < 8; ++i) {
                const auto value = static_cast<std::uint16_t>(std::lerp(float(from.corners[i]), float(to.corners[i]), share) + 0.5f);
                std::memcpy(data.stream.data() + flare.offset + corners[i/2] + i%2*2, &value, 2);
            }
        }
        for (const auto &v : views) {
            const auto old = previous->views.find(v.lens);
            if (old == previous->views.end()) continue;
            Motion move;
            if (!continuous(old->second, v.camera, move)) continue;
            allowed[v.lens] = true;
            const Camera c = camera_at(old->second, v.camera, move, share);
            std::memcpy(data.stream.data() + v.offset, c.block.data(), 160);
            std::memcpy(data.stream.data() + v.eye, c.eye.data(), 16);
        }
        for (const auto &m : marks) {
            if (!goes_on(m.key.view, allowed)) continue;
            const auto *a = previous->get(m, approach.get()), *b = current->get(m);
            if (!a || !b || !std::memcmp(a, b, m.key.stream ? m.rows * 16 : 64)) continue;
            auto *out = data.stream.data() + m.offset;
            if (m.key.mesh == effect_quad || m.key.mesh == draw_spot) {
                const bool spot = m.key.mesh == draw_spot; // it lies on the ground, and jumps from one to the next
                Motion move;
                if (!move.pair(a, b, spot ? 4.0f : 30.0f, spot ? 0.9f : 0.02f)) continue;
                Matrix to;
                std::memcpy(to.data(), share == 0 ? a : b, sizeof to);
                if (share > 0 && share < 1) store(to.data(), move.at(share));
                std::memcpy(out, to.data(), sizeof to);
            } else if (m.key.mesh == attention) {
                if (m.key.stream == sign_position) {
                    XMFLOAT4 x, y;
                    std::memcpy(&x, a, 16);
                    std::memcpy(&y, b, 16);
                    if (XMVectorGetX(XMVector3LengthSq(XMLoadFloat4(&x) - XMLoadFloat4(&y))) < 30*30)
                        skin_at(a, b, share, out, 1, false);
                } else {
                    Matrix x{}, y{};
                    x[15] = y[15] = 1;
                    std::memcpy(x.data(), a, 48);
                    std::memcpy(y.data(), b, 48);
                    Motion move;
                    if (!move.pair(x.data(), y.data(), 0, 0.97f)) continue;
                    if (share > 0 && share < 1) store(x.data(), move.at(share));
                    std::memcpy(out, share == 1 ? b : x.data(), 48);
                }
            } else if (!m.key.stream) {
                if (share > 0 && share < 1 && ring_restart(m, a, b))
                    std::memcpy(out, b, 15 * 16);
                else
                    transform(a, b, share, out);
            } else {
                Mark base = m;
                base.key.stream = 0;
                base.rows = 15;
                const auto *x = previous->get(base, approach.get()), *y = current->get(base);
                Motion move;
                if (x && y && move.pair(x, y, 30, 0.02f)) skin_at(a, b, share, out, m.rows, m.key.stream & 1);
            }
        }
        draw_tails(share, allowed);
        renderer::List next;
        next.vif = list.vif;
        next.share = share;
        std::ranges::copy(list.vu1_data(), next.vu1_data().begin());
        renderer::Packets gs(target, packets);
        gs.resume_figures(figures);
        renderer::VectorPrograms vu(programs, next.vu1_data(), gs);
        vu.moved(share != 1);
        (void)next.run(data, vu, gs);
        figures = gs.figures();
    }
};

constexpr Address model = 0x26831c, attachment = 0x2692dc, simple = 0x25364c, draw_model = 0x3b45e8;
constexpr Address rigid = 0x3b4818, skinned = 0x3b4a60;
constexpr Address rigid_range = 0x3b5048, weighted_range = 0x3b5368, bone_range = 0x3b5508;
constexpr Address camera = 0x3baf98, material_camera = 0x3bbdc8;
constexpr Address skin = 0x3ba2a0, vertex_stream = 0x3ba7d8;
constexpr Address sun = 0x2825c8;
constexpr Address sprite = 0x16ce94, ring = 0x16a560, trail = 0x16ba50, trail_places = 0x16baf0; // SpriteParticle, CylinderParticle, PolylineParticle
constexpr Address strip = 0x254638, coloured_strip = 0x3b1268;                                  // drawPacket_ and dmaPacket_addTriangleStrip
constexpr Address spot_at = 0x28607c, spot_below = 0x2861d8, spot_ray = 0x286558, spot_line = 0x286898, new_spot = 0x285e0c, draw_box = 0x2880b8,
                  draw_shadows = 0x2874b4;                             // shadow_place..., shadow_newSpot, shadow_drawBox, shadow_draw
constexpr Address spots = 0x64f700, spot_count = 0x650b00, spot_to_world = 0x64aea0; // shadow_spots, shadow_spotCount, shadow_toWorld
constexpr unsigned most_spots = 64, size_of_a_spot = 0x50;

struct Sources {
    Address sun_lens{};
    std::unordered_map<Address, Address> lenses, copies;
    std::unordered_map<Address, unsigned> prepared; // how often each camera has been, in this field
    std::unordered_map<Address, Key> objects, vertices, signs, strips;
    std::unordered_map<Address, Tail> tails;
    std::unordered_map<Address, unsigned> asked; // for a spot, by each owner
};

template<class Map> auto find(const Map &map, Address address) -> typename Map::mapped_type
{
    const auto it = map.find(address);
    return it == map.end() ? typename Map::mapped_type{} : it->second;
}

} // namespace

// The private near geometry uses the same fifteen-row VU transform as a
// regular draw. Preserve local stretch and shear while the joints turn.
bool interpolate_figure(const float *a, const float *b, float share, std::uint8_t *out)
{
    return transform(a, b, share, out);
}

struct Between::Parts {
    Jumps &jumps;
    DrawingThread &drawing;
    bool hidden;
    static thread_local Parts *current;
    std::vector<Address> watched;
    Sources now, last;
    bool unavailable = false;
    Address owner{}, mesh{}, state{}, view{}, influences{};
    Key part{};
    unsigned lists{}, cameras{}, objects{}, skins{}, signs{}, effects{};
    // The particle that is drawn: its quads so far, the strips of this quad that are still to come, and those of a trail's newest part
    Address particle{};
    unsigned quads{}, strips{}, pass{}, divisions{};
    bool trail_moves = false;
    float trail_step = 1;
    Key strip_key{};
    // The spots: who has asked for the one that is placed, and for each of the game's list
    Address spot_owner{}, spot_view{}, spots_here{}, spot_count_here{}, spot_to_world_here{};
    unsigned spot_number{};
    std::array<Key, most_spots> spot_keys{};

    // The worker alone advances this history.
    std::shared_ptr<History> before = std::make_shared<History>(), history = std::make_shared<History>();
    bool interrupted = false, moving = false;

    struct Notes final : renderer::ListNotes {
        Parts &parent;
        explicit Notes(Parts &p) : parent(p) {}
        std::vector<View> views;
        std::vector<Mark> marks;
        std::vector<Weather> weather;
        std::vector<Flare> flares;
        std::vector<TailQuad> tails;
        std::unique_ptr<History> approach;

        void model_upload(const Mark &m)
        {
            marks.push_back(m);
            const auto *old = ShapeWatch::previous;
            if (!old) return;
            // Copy into this list on the game thread. Never retain a view
            // into the caller's pose map or mutate a replay's older history.
            const auto save = [&](const Mark &mark) {
                const auto &k = mark.key;
                const auto it = old->find({k.model, k.mesh, k.shape, k.group, k.stream});
                if (it == old->end() || it->second.size() != mark.rows * 4) return;
                if (!approach) approach = std::make_unique<History>();
                approach->add(mark, reinterpret_cast<const std::uint8_t *>(it->second.data()));
            };
            save(m);
            if (m.key.stream) {
                // Skinning also needs its base transform for the motion test.
                Mark base = m;
                base.key.stream = 0;
                base.rows = 15;
                save(base);
            }
        }

        void begin(renderer::List &list, const renderer::ListData &source, renderer::Vu1 &vu, renderer::Packets &gs) override
        {
            auto &p = parent;
            const auto *programs = dynamic_cast<const renderer::VectorPrograms *>(&vu);
            if (!programs || !gs.complete()) { p.interrupted = true; return; }
            for (auto &v : views) {
                if (v.eye + 32 > source.stream.size() || renderer::load<unsigned>(source.stream.data()+v.eye+16) != 400) {
                    p.interrupted = true;
                    return;
                }
                std::memcpy(v.camera.eye.data(), source.stream.data() + v.eye, 16);
                const auto it = p.before->views.find(v.lens);
                Motion move;
                if (it != p.before->views.end() && it->second.block != v.camera.block && continuous(it->second, v.camera, move))
                    p.moving = true;
                p.history->views[v.lens] = v.camera;
                auto &h = *p.history;
                const auto count = ++h.uses[v.lens];
                if (!h.main || count > h.uses[h.main]) h.main = v.lens;
            }
            for (const auto &m : marks) {
                const auto *from = source.stream.data() + m.offset;
                p.history->add(m, from);
                if (const auto *old = p.before->get(m, approach.get()); old && std::memcmp(old, from, m.key.stream ? m.rows * 16 : 64)) p.moving = true;
            }
            auto copy = std::make_shared<Snapshot>(list, source, *programs, gs, p.drawing, p.before, p.history);
            for (auto &f : flares) {
                const auto *bytes = source.stream.data() + f.offset;
                auto &spots = p.history->spots[f.lens];
                f.number = spots.size();
                Spot s{renderer::load<unsigned>(bytes + 32) & 0xffffff, renderer::load<unsigned>(bytes + 48), {}};
                for (unsigned i = 0; i < 4; ++i) std::memcpy(s.corners.data() + i*2, bytes + corners[i], 4);
                spots.push_back(s);
            }
            for (auto &t : tails) std::memcpy(t.corners.data(), source.stream.data() + t.offset, sizeof t.corners);
            copy->tails = std::move(tails);
            copy->weather = std::move(weather);
            copy->flares = std::move(flares);
            copy->views = std::move(views);
            copy->marks = std::move(marks);
            copy->approach = std::move(approach);
            p.drawing.begin_list([copy](renderer::Backend &to, float share, renderer::FigureMask &figures) {
                copy->draw(to, share, figures);
            });
        }
        void end() override { parent.drawing.end_list(); }
    };

    Notes &notes_for(renderer::ListData &data)
    {
        if (!data.notes) {
            data.notes = std::make_shared<Notes>(*this);
            ++lists;
        }
        return static_cast<Notes &>(*data.notes);
    }

    template<Address function> static void watch(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        const auto arg = [&](int i) { return static_cast<Address>(call.integers[i]); };
        const auto word = [](Address a) -> Address {
            // A mod can supply its own draw call or leave an optional argument empty.
            for (const auto range : {ram, ram_second, ram_third, scratchpad, stack_range, mods_range})
                if (range.contains(a) && a <= range.end - 4) return renderer::load<Address>(at<const std::uint8_t>(a));
            if ((drawing_range.contains(a) || drawing_third.contains(a)) && drawing_memory().contains(physical(a), 4))
                return renderer::load<Address>(at<const std::uint8_t>(a));
            return 0;
        };
        if constexpr (function == model || function == attachment || function == simple)
            p.owner = arg(0);
        if constexpr (function == camera) {
            // The first allocation in I3dCamera_prepare is 64 quadwords from the top.
            const Address block = physical(word(arg(0) + 0x18) - 1024) & ~15u;
            // A film scene prepares its camera twice in a field, first as it was, then as it is now, and a list can use both. So the second one goes with
            // the second one of the field before. A camera lies at a multiple of 16.
            p.now.lenses[block] = arg(1) + std::min(p.now.prepared[arg(1)]++, 15u);
        }
        if constexpr (function == material_camera)
            p.now.copies[physical(arg(0)) + 16] = physical(arg(1));
        if constexpr (function == sun)
            p.now.sun_lens = find(p.now.lenses, physical(word(arg(0) + 0x834)));
        if constexpr (function == attention) {
            const auto packet = physical(arg(0));
            const auto lens = find(p.now.lenses, physical(word(arg(1) + 0x834)));
            if (!lens) return;
            Key key{lens, arg(2), attention, word(arg(2) + 0x60), 0, sign_axes};
            // TEST and ALPHA take three quadwords each. Axes take four,
            // UV two, the first billboard four and a new ALPHA three.
            p.now.signs[packet + 7*16] = key;
            key.stream = sign_position;
            p.now.signs[packet + 13*16] = p.now.signs[packet + 20*16] = key;
        }
        if constexpr (function == draw_model) {
            p.state = p.influences = 0;
            p.part = {};
            p.mesh = arg(1);
            p.view = physical(word(arg(0) + 0x834));
        }
        if constexpr (function == rigid || function == skinned)
            p.state = arg(3);
        if constexpr (function == rigid_range || function == weighted_range || function == bone_range) {
            // Both upload paths have stored state.address by the time they queue the meshes.
            // The first mesh identifies the single bone too. All ranges of a rigid group share one upload.
            if (!p.state || !p.owner) return;
            const auto address = physical(word(p.state + 0x90)) + 16;
            if (!ram.contains(address) && !drawing_memory().contains(address)) return;
            p.part = {find(p.now.lenses, p.view), p.owner, p.mesh, word(p.state + 0xa0), arg(1), 0};
            p.now.objects[address] = p.part;
            p.influences = 0;
        }
        const auto byte = [](Address a) -> int { return ram.contains(a) ? *at<const std::uint8_t>(a) : 0; };
        if constexpr (function == sprite || function == ring || function == trail) {
            p.particle = arg(0);
            p.quads = p.strips = p.divisions = 0;
            p.trail_moves = function == trail && byte(arg(0) + 0x178); // stepped
        }
        if constexpr (function == trail_places) {
            p.divisions = p.trail_moves ? static_cast<unsigned>(byte(arg(0) + 0x179)) : 0;
            const int steps = byte(arg(0) + 0x176) - byte(arg(0) + 0x177) + 1; // historyStep, fieldsLeft
            p.trail_step = 1.0f / static_cast<float>(std::max(1, steps));
        }
        if constexpr (function == effect_quad) {
            p.strips = !p.particle || !word(arg(0) + 0x264) ? 0 : word(arg(1) + 0x14) < 6 ? 1 : 2; // no packet: nothing is drawn. Some ways to blend take two
            p.pass = 0;
            const auto block = physical(word(arg(0) + 0x26c)); // GameEffectGraphics' own camera
            auto lens = find(p.now.lenses, block);
            if (!lens) lens = find(p.last.lenses, block);
            p.strip_key = {lens, p.particle, effect_quad, word(p.particle + 0xc), word(p.particle + 8), ++p.quads}; // a new one can take the place of an old one, with another birthday
        }
        if constexpr (function == strip || function == coloured_strip) {
            if (!p.strips) return;
            --p.strips;
            if (!p.strip_key.view) return;
            const auto packet = physical(arg(0));
            p.now.strips[packet + 16] = p.strip_key;
            if (function == coloured_strip && p.strip_key.mesh == effect_quad && p.quads <= p.divisions)
                p.now.tails[packet + 13 * 16] = {p.strip_key, p.pass, p.quads - 1, p.divisions, p.trail_step};
            ++p.pass;
        }
        if constexpr (function == spot_at) p.spot_owner = 0;
        if constexpr (function == spot_below || function == spot_ray || function == spot_line) {
            p.spot_owner = arg(function == spot_below ? 1 : 2); // behind one or two positions
            p.spot_number = ++p.now.asked[p.spot_owner];
        }
        if constexpr (function == new_spot) {
            const auto n = word(p.spot_count_here);
            if (n < most_spots) p.spot_keys[n] = p.spot_owner ? Key{0, p.spot_owner, draw_spot, p.spot_number, 0, 1} : Key{};
        }
        if constexpr (function == draw_shadows) p.spot_view = physical(word(arg(0) + 0x834));
        if constexpr (function == draw_spot || function == draw_box) {
            p.strips = 0;
            const auto n = std::min(word(p.spot_count_here), most_spots);
            for (unsigned i = 0; i < n; ++i) {
                if (!p.spot_keys[i].model || std::memcmp(at<>(p.spots_here + i * size_of_a_spot + 0x10), at<>(p.spot_to_world_here), 64)) continue;
                p.strip_key = p.spot_keys[i];
                p.strip_key.view = find(p.now.lenses, p.spot_view);
                if (!p.strip_key.view) p.strip_key.view = find(p.last.lenses, p.spot_view);
                p.strips = function == draw_spot ? 1 : 6;
                break;
            }
        }
        if constexpr (function == skin)
            p.influences = arg(3);
        if constexpr (function == vertex_stream) {
            // VU0 has already skinned mixed weights. Keep the matching sums, never run skin() again.
            if (!p.influences || (arg(2) != 476 && arg(2) != 556) || word(arg(0) + 12)) return;
            Key k = p.part;
            k.stream = p.influences | (arg(2) == 556);
            p.now.vertices[physical(word(arg(0)))] = k;
            if (arg(2) == 556) p.influences = 0;
        }
    }

    // Check the whole set before taking even one entry. Another watch must keep its place.
    template<Address... functions> bool install()
    {
        const GameMap &map = kernel.map();
        const auto available = [&](Address function) {
            const auto here = map.places.here(function);
            const auto *entry = here ? map.find(here) : nullptr;
            if (!entry || !(function == draw_model ? ShapeWatch::available(jumps, here) : jumps.is_free(here))) {
                tell("No pictures between steps. Cannot watch %s (%08X)", entry ? entry->name.c_str() : "missing function", function);
                return false;
            }
            watched.push_back(here);
            return true;
        };
        if (!(available(functions) && ...)) {
            watched.clear();
            return false;
        }
        std::size_t i = 0;
        const auto add = [&](Address function, Entry entry) {
            auto here = watched[i++];
            if (function == draw_model) ShapeWatch::set(jumps, here, ShapeWatch::between, entry);
            else jumps.watch(here, entry);
        };
        (add(functions, watch<functions>), ...);
        return true;
    }

    static void collect(renderer::ListData &data, Address address, std::size_t size)
    {
        auto &p = *current;
        const auto start = static_cast<unsigned>(data.stream.size() - size);
        if (start < 4) return;
        const auto *bytes = data.stream.data() + start;
        const auto command = renderer::load<unsigned>(bytes - 4);
        const auto notes = [&]() -> Notes & {
            return p.notes_for(data);
        };
        const auto source = [&](auto member) {
            auto value = find(p.now.*member, address);
            if (value == decltype(value){}) value = find(p.last.*member, address);
            return value;
        };
        if (size == 48 && (command == 0x6c0303ee || command == 0x6c028001)) {
            const Key key = source(&Sources::signs);
            if (key.stream == sign_axes && command == 0x6c0303ee) {
                notes().marks.push_back({key, start, 3});
                ++p.signs;
            } else if (key.stream == sign_position && command == 0x6c028001 && renderer::load<unsigned>(bytes + 36) == 0x712)
                notes().marks.push_back({key, start + 16, 1});
        // Long material packets have the same unpack command as snow.
        } else if ((size == 19*16 && command == 0x6c128000 && !source(&Sources::copies)) || (size == 18*16 && command == 0x6c118000)) {
            Weather w{start, {}};
            std::memcpy(w.clip.data(), bytes, 64);
            notes().weather.push_back(w);
        } else if (size == 128 && command == 0x50000008 && renderer::load<std::uint64_t>(bytes) == 0xd400000000008001ull &&
                   renderer::load<std::uint64_t>(bytes+8) == 0x5135135135130ull && renderer::load<unsigned>(bytes+16) == 0x15c) {
            if (auto lens = p.now.sun_lens ? p.now.sun_lens : p.last.sun_lens)
                notes().flares.push_back({lens, start, 0});
        } else if (size == 17 * 16 && command == 0x6c108000 && renderer::load<unsigned>(bytes) == 400 &&
            renderer::load<unsigned>(bytes + 4) == 993 && renderer::load<unsigned>(bytes + 8) == 978) {
            const Key key = source(&Sources::objects);
            if (key.model && key.view) {
                notes().model_upload({key, start + 16, 15});
                ++p.objects;
            }
        } else if (size == 11 * 16 && renderer::load<unsigned>(bytes + 12) == 0x6c098000 && renderer::load<unsigned>(bytes + 84) == 0x3d6) {
            const Key key = source(&Sources::strips);
            if (key.view) {
                notes().marks.push_back({key, start + 96, 4});
                ++p.effects;
            }
        } else if (size == 8 * 16 && command == 0x6c0401dc) {
            const Tail tail = source(&Sources::tails);
            if (tail.key.view) notes().tails.push_back({tail, start});
        } else if ((command & 0xff00ffff) == 0x6c0001dc || (command & 0xff00ffff) == 0x6c00022c) {
            if (size > 80 * 16 || ((command >> 16) & 255) != size / 16) return;
            const auto key = source(&Sources::vertices);
            if (key.view && key.stream && (key.stream & 1) == ((command & 1023) == 556)) {
                notes().model_upload({key, start, static_cast<unsigned>(size / 16)});
                ++p.skins;
            }
        } else {
            Address block;
            unsigned offset, eye;
            if (size == 160 && command == 0x6c0a8006) {
                block = address;
                offset = start;
                eye = start + 160 + 8 + 64;
            } else if ((size == 17 * 16 || size == 19 * 16) && (command & 0xff00ffff) == 0x6c008000) {
                block = source(&Sources::copies);
                offset = start + static_cast<unsigned>(size) - 176;
                eye = offset - 32;
            } else return;
            auto lens = find(p.now.lenses, block);
            if (!lens) lens = find(p.last.lenses, block);
            if (!lens || (!ram.contains(block, 1024) && !drawing_memory().contains(block, 1024)) ||
                std::memcmp(data.stream.data() + offset, at<>(block), 160)) return;
            Camera c{};
            std::memcpy(c.block.data(), data.stream.data() + offset, 160);
            std::memcpy(c.projection.data(), at<>(block + 0x120), 64);
            std::memcpy(c.pose.data(), at<>(block + 0x3a0), 64);
            notes().views.push_back({lens, offset, eye, c});
            ++p.cameras;
        }
    }
};
thread_local Between::Parts *Between::Parts::current = nullptr;

Between::Between(Jumps &jumps, DrawingThread &drawing, bool hidden)
    : parts_(new Parts{jumps, drawing, hidden, {}, {}, {}}) {}

Between::~Between()
{
    observe(false);
    const auto &p = *parts_;
    if (p.hidden)
        tell("Between: %u lists, %u camera uploads, %u model transforms, %u skinned streams, %u signs, %u effects and shadows", p.lists, p.cameras, p.objects, p.skins, p.signs, p.effects);
}

void Between::observe(bool on)
{
    auto &p = *parts_;
    if (p.unavailable || on == (Parts::current == &p)) return;
    if (on) {
        const auto &places = kernel.map().places;
        p.spots_here = places.here(spots), p.spot_count_here = places.here(spot_count), p.spot_to_world_here = places.here(spot_to_world);
        if (!p.spots_here || !p.spot_count_here || !p.spot_to_world_here) {
            tell("No pictures between steps. Missing shadow data (%08X)", !p.spots_here ? spots : !p.spot_count_here ? spot_count : spot_to_world);
            p.unavailable = true;
            return;
        }
        if (!p.install<model, attachment, simple, draw_model, rigid, skinned, rigid_range, weighted_range, bone_range,
                       camera, material_camera, skin, vertex_stream, sun, attention, sprite, ring, trail, trail_places, effect_quad,
                       spot_at, spot_below, spot_ray, spot_line, new_spot, draw_spot, draw_box, draw_shadows, strip, coloured_strip>()) {
            p.unavailable = true;
            return;
        }
        Parts::current = &p;
        p.jumps.renew(p.watched);
        renderer::List::note = Parts::collect;
    } else {
        renderer::List::note = nullptr;
        const auto shapes = kernel.map().places.here(draw_model);
        for (const auto address : p.watched) {
            if (address == shapes) ShapeWatch::set(p.jumps, address, ShapeWatch::between, nullptr);
            else p.jumps.stop_watching(address);
        }
        p.watched.clear();
        p.now = {}, p.last = {};
        p.owner = p.mesh = p.state = p.view = p.influences = 0;
        p.part = {};
        Parts::current = nullptr;
    }
}

bool Between::observing() const { return Parts::current == parts_.get(); }

void Between::include_figure(renderer::ListData &data)
{
    if (auto *p = Parts::current) p->notes_for(data);
}

void Between::next_field()
{
    auto &p = *parts_;
    p.last = std::move(p.now);
    p.now = {};
    p.particle = p.spot_owner = 0, p.strips = 0;
}

void Between::finish(DrawingThread::Show show, bool stop)
{
    auto &p = *parts_;
    if (p.interrupted || !p.history->follows(*p.before) || (!p.moving && !p.hidden)) show.draw = {};
    // Saving every render target is expensive at high resolutions. A still
    // menu or a field without a camera has nothing to interpolate. Keep the
    // history so we notice motion again and resume on its next step.
    if (!p.hidden && (!p.moving || !p.history->main || p.interrupted)) show.next = {};
    p.drawing.finish_picture(std::move(show));
    p.before = std::exchange(p.history, std::make_shared<History>());
    if (stop || p.interrupted) p.before = std::make_shared<History>();
    p.interrupted = p.moving = false;
}

} // namespace ae3
