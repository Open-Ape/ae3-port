#include "distance.h"

#include "between.h"
#include "bytes.h"
#include "hardware.h"
#include "jumps.h"
#include "shape_watch.h"
#include "kernel.h"
#include "log.h"
#include "vector_programs.h"
#include "texture_sum.h"

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <bit>
#include <cstring>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ae3 {
// Shared with regular model uploads in between.cpp. The endpoints
// are complete transform/inverse/basis/normal blocks of 15 vectors.
bool interpolate_figure(const float *a, const float *b, float share, std::uint8_t *out);

namespace {

using namespace DirectX;

// Only read the field's resident objects. In particular a value in an
// unrecognised file is never an address in the port or in a mod.
const std::uint8_t *bytes(Address p, std::size_t n)
{
    return p && ram.contains(p, n) ? at<const std::uint8_t>(p) : nullptr;
}

template<class T = Address> T read(Address p)
{
    const auto *v = bytes(p, sizeof(T));
    return v ? renderer::load<T>(v) : T{};
}

std::string_view name(Address p, unsigned size = 64)
{
    if (const auto *first = bytes(p, size)) {
        const auto *end = std::find(first, first + size, 0);
        if (end != first + size) return {reinterpret_cast<const char *>(first), static_cast<std::size_t>(end - first)};
    }
    return {};
}

bool prop(std::string_view n)
{
    if (n.empty()) return false;
    for (auto prefix : {"sw_", "a_ex_load", "itm_", "ape_", "item_", "enemy_", "monkey_"})
        if (n.starts_with(prefix)) return false;
    // The numbered arches along Tomoki City's roads are rigid props.
    // Keep the moving gates and all scene-controlled objects out.
    for (auto arch : {"gate_n1_ins_", "gate_n2_ins_", "gate_n3_ins_"})
        if (n.starts_with(arch)) return true;
    for (auto word : {"dummy", "door", "gate", "mirror", "movie", "screen", "maku_", "omachi", "eisya",
                      "_beam", "_laser", "kaze", "suimen", "a_tg_tv_"})
        if (n.find(word) != n.npos) return false;
    return true;
}

struct Camera {
    XMMATRIX view;
    float zoom, width, height, end;

    bool load(Address camera)
    {
        const Address lens = read(camera), prepared = read(camera + 4) & 0x0fffffff;
        const float near_plane = read<float>(lens), angle = read<float>(lens + 244);
        if (!(angle > 0 && angle < 180 && near_plane > 0)) return false;
        zoom = 60 / angle;
        width = read<float>(lens + 12) / near_plane;
        height = read<float>(lens + 20) / near_plane;
        end = read<float>(lens + 4);
        const auto matrix = read<XMFLOAT4X4>(prepared + 0xe0);
        view = XMLoadFloat4x4(&matrix);
        return width > 0 && height > 0 && end > 0;
    }

    float distance(Address model, FXMMATRIX world) const
    {
        auto sphere = read<XMFLOAT4>(model + 0xc0);
        const float radius = sphere.w * std::max({XMVectorGetX(XMVector3Length(world.r[0])),
                                                  XMVectorGetX(XMVector3Length(world.r[1])),
                                                  XMVectorGetX(XMVector3Length(world.r[2]))});
        const auto eye = XMVector3Transform(XMVector3Transform(XMLoadFloat4(&sphere), world), view);
        const float z = XMVectorGetZ(eye);
        if (!(radius > 0 && z + radius > 0 && z - radius < end &&
              std::abs(XMVectorGetX(eye)) < z * width + 2 * radius &&
              std::abs(XMVectorGetY(eye)) < z * height + 2 * radius)) return 0;
        return XMVectorGetX(XMVector3Length(eye)) / zoom;
    }
};

// Snapshot the TIM2 upload that the scene bound to this layer. The slot
// can be reused even without a room change, so compare all levels and
// palette bytes before sharing an earlier snapshot with another list.
using Image = std::shared_ptr<const renderer::SceneryImage>;
struct Pictures {
    std::array<Image, 512> slots;
    // Only figure slots keep the packed palette and mip bytes. Equality of
    // addresses alone cannot detect an in-place animation or a mod update.
    using Packed = std::vector<std::uint8_t>;
    std::array<Packed, 512> packed;
    std::size_t kept = 0, verify = 0;

    Image get(Address slot, unsigned index, std::size_t &remaining, bool figure = false)
    {
        const auto tex = read(slot + 4), pal = read(slot + 8);
        if (!tex || !pal || index >= slots.size() || !bytes(tex, 0x128) || read(tex + 4) != 1 || read(tex + 12) ||
            !bytes(pal, 0x30) || read(pal + 4) != 2 || read(pal + 12) || read(slot + 12)) return {};
        const auto format = (read(tex + 32) >> 20) & 63;
        const bool four = format == 0x14;
        const unsigned count = four ? 16 : 256;
        if ((!four && format != 0x13) || read(pal + 32) != 1 || read(pal + 36) != count || read(pal + 40)) return {};
        const auto *palette = bytes(read(pal + 44), count * 4);
        const unsigned width = read(tex + 0x11c), height = read(tex + 0x120), levels = read(tex + 0x118);
        if (!palette || !width || !height || width > 1024 || height > 1024 || !levels || levels > 7 ||
            width != (1u << ((read(tex + 16) >> 26) & 15)) || height != (1u << ((read(tex + 16) >> 30 | read(tex + 20) << 2) & 15))) return {};
        struct Level { const std::uint8_t *data; unsigned pixels, size; };
        std::array<Level, 7> levels_of{};
        const unsigned palette_size = count * 4;
        std::size_t total = 0, packed_size = palette_size;
        for (unsigned i = 0; i < levels; ++i) {
            const auto place = tex + 0x38 + i * 32;
            const auto w = std::max(1u, width >> i), h = std::max(1u, height >> i);
            const auto pixels = w * h, size = four ? (pixels + 1) / 2 : pixels;
            const auto *data = bytes(read(place + 16), size);
            if (!data || (read(place + 8) & 4095) != w || (read(place + 12) & 4095) != h ||
                read(place + 20) != (size + 15) / 16) return {};
            if (!figure) {
                if (pixels * 4 > remaining) return {};
                remaining -= pixels * 4;
            }
            levels_of[i] = {data, pixels, size};
            total += pixels;
            packed_size += size;
        }
        const auto &old = slots[index];
        const bool same_layout = old && old->figure == figure && old->width == width &&
                                 old->height == height && old->levels == levels - 1;
        auto &saved = packed[index];
        if (figure) {
            // Charge comparisons as well as hashes across all figures in
            // this frame. A changed source pays for both, even on a miss.
            if (same_layout && saved.size() == packed_size) {
                if (packed_size > verify) return {};
                verify -= packed_size;
                bool same = !std::memcmp(saved.data(), palette, palette_size);
                std::size_t at = palette_size;
                for (unsigned i = 0; i < levels && same; ++i) {
                    const auto &l = levels_of[i];
                    same = !std::memcmp(saved.data() + at, l.data, l.size);
                    at += l.size;
                }
                if (same) return old;
            }
            // Hash each packed byte once, plus the reordered palette for
            // texture packs. Conversion still has its own RGBA budget.
            if (packed_size + palette_size > verify || total * 4 > remaining) return {};
            verify -= packed_size + palette_size;
            remaining -= total * 4;
        }
        std::array<std::uint64_t, 2> upload{};
        auto sum = renderer::texture_sum({palette, palette_size});
        for (unsigned i = 0; i < levels; ++i) {
            const auto &l = levels_of[i];
            const auto digest = renderer::texture_sum({l.data, l.size});
            if (!i) upload = digest;
            for (unsigned j = 0; j < 2; ++j) sum[j] = (sum[j] ^ digest[j]) * 0x9E3779B97F4A7C15ull;
        }
        if (!figure && same_layout && old->sum == sum) return old;

        auto image = std::make_shared<renderer::SceneryImage>();
        image->figure = figure;
        image->width = width;
        image->height = height;
        image->levels = levels - 1;
        image->sum = sum;
        image->upload = upload;
        image->colours.reserve(total);
        std::array<unsigned, 256> table{};
        for (unsigned i = 0; i < count; ++i) {
            // The second and third groups of eight exchange places in a 256-colour CLUT.
            const auto entry = four ? i : (i & ~24u) | ((i & 8) << 1) | ((i & 16) >> 1);
            table[i] = renderer::load<std::uint32_t>(palette + entry * 4);
        }
        image->palette = renderer::palette_sum(std::span(table).first(count));
        for (unsigned i = 0; i < levels; ++i) {
            const auto *data = levels_of[i].data;
            const auto pixels = levels_of[i].pixels;
            for (unsigned j = 0; j < pixels; ++j) {
                const auto c = table[four ? (data[j / 2] >> (j % 2 * 4)) & 15 : data[j]];
                image->colours.push_back(c);
                image->lowest_alpha = std::min(image->lowest_alpha, c >> 24);
                image->highest_alpha = std::max(image->highest_alpha, c >> 24);
            }
            if (!i) image->top_alpha = image->highest_alpha;
        }
        if (slots[index]) kept -= slots[index]->colours.size() * 4;
        if (kept + total * 4 > (24u << 20)) {
            slots.fill({});
            for (auto &entry : packed) entry = Packed{};
            kept = 0;
        }
        if (figure) {
            if (saved.size() != packed_size) saved = Packed(packed_size);
            std::memcpy(saved.data(), palette, palette_size);
            std::size_t at = palette_size;
            for (unsigned i = 0; i < levels; ++i) {
                const auto &l = levels_of[i];
                std::memcpy(saved.data() + at, l.data, l.size);
                at += l.size;
            }
        } else if (!saved.empty()) saved = Packed{};
        kept += total * 4;
        return slots[index] = std::move(image);
    }
};

// Private VIF, VU and GS state. Never upload or read back console memory.
struct Output final : renderer::Backend {
    renderer::Packets &gs;
    const Image &image;
    Output(renderer::Packets &destination, const Image &picture) : gs(destination), image(picture) {}
    void draw(const renderer::Draw &d) override
    {
        if (d.kind == renderer::Kind::triangles && d.path == renderer::Path::program && d.state.texture.on &&
            (d.state.depth.test == renderer::DepthTest::greater || d.state.depth.test == renderer::DepthTest::greater_equal)) {
            auto draw = d;
            draw.scenery = image;
            gs.draw_scenery(draw);
        }
    }
    void upload(const renderer::Upload &) override { throw std::runtime_error("scenery upload"); }
    void copy(const renderer::Copy &) override { throw std::runtime_error("scenery copy"); }
    std::vector<std::uint8_t> download(const renderer::Area &) override { throw std::runtime_error("scenery download"); }
    void load_palette(const renderer::PaletteLoad &) override {}
    void flush_textures() override {}
};

// The four parts of a rigid draw are transform, vertex setup, material
// and strips. The live call supplies camera, lighting and matching layer state.
struct Extra final : renderer::Scenery {
    renderer::ListData data;
    Image image;
    void draw(renderer::List &from, renderer::Vu1 &vu, renderer::Packets &gs) const override
    {
        const auto *programs = dynamic_cast<const renderer::VectorPrograms *>(&vu);
        if (!programs || !gs.can_fork()) return;
        renderer::List list;
        list.vif = from.vif;
        std::ranges::copy(from.vu1_data(), list.vu1_data().begin());
        Output out(gs, image);
        renderer::Packets packets(out, gs);
        renderer::VectorPrograms copy(*programs, list.vu1_data(), packets);
        copy.moved(true);
        try {
            (void)list.run(data, copy, packets);
        } catch (const renderer::CannotDraw &) {
            throw;
        } catch (const std::runtime_error &problem) {
            static thread_local unsigned failures;
            if (failures < 3) {
                ++failures;
                tell("Scenery skipped: %s", problem.what());
            }
        }
    }
    std::uint8_t *append(Address address, std::size_t size, std::size_t *remaining = nullptr)
    {
        const auto *p = bytes(address, size);
        if (!p || size > (512u << 10) - data.stream.size()) return nullptr;
        if (remaining) {
            if (size > *remaining) return nullptr;
            *remaining -= size;
        }
        auto *result = data.stream.room(size);
        std::memcpy(result, p, size);
        data.stream.take(size);
        return result;
    }
    // No jumps, nested calls, scratchpad or wrapped addresses in these
    // resource chains. Reject any other layout and leave the draw out.
    bool chain(Address p, std::size_t *remaining = nullptr)
    {
        for (unsigned i = 0; i < 256; ++i) {
            if ((p & 15) || !append(p + 8, 8, remaining)) return false;
            const auto tag = read(p), kind = tag >> 28, size = (tag & 0xffff) * 16;
            if (kind != 1 && kind != 3 && kind != 6) return false;
            if (size && !append(kind == 3 ? read(p + 4) : p + 16, size, remaining)) return false;
            if (kind == 6) return true;
            p += 16 + (kind == 3 ? 0 : size);
        }
        return false;
    }
};

struct Material {
    bool sorted;
    bool fog;
    std::array<Address, 11> attributes;
    bool has_clamp = false;
    std::array<Address, 4> clamp{};
    auto operator<=>(const Material &) const = default;
};

struct Piece {
    Address setup, strips, group, count;
    XMFLOAT4X4 pose;
    unsigned index;
    float depth;
    std::string texture;
    bool write(Extra &extra, Address call, Address slot) const
    {
        const auto matrix = read(call + 4);
        if (!matrix || read(matrix) != 0x60000011 || read(matrix + 12) != 0x6c108000 || read(matrix + 272) != 0x14000008)
            return false;
        auto *block = extra.append(matrix + 8, 280);
        if (!block) return false;
        const auto model = XMLoadFloat4x4(&pose);
        XMMATRIX basis = XMMatrixIdentity();
        for (int i = 0; i < 3; ++i) basis.r[i] = XMVector3Normalize(model.r[i]);
        XMFLOAT4X4 inverse, rotation, normal;
        XMStoreFloat4x4(&inverse, XMMatrixInverse(nullptr, model));
        XMStoreFloat4x4(&rotation, basis);
        XMStoreFloat4x4(&normal, XMMatrixTranspose(basis));
        std::memcpy(block + 24, &pose, 64);
        std::memcpy(block + 88, &inverse, 64);
        std::memcpy(block + 152, &rotation, 48);
        std::memcpy(block + 200, &normal, 64);
        if (!extra.chain(setup)) return false;
        auto *control = extra.append(call + 40, 72);
        const auto *bounds = bytes(group, 16);
        if (!control || !bounds) return false;
        std::memcpy(control + 24, bounds, 16);
        renderer::store(control + 44, 0x8000u);
        renderer::store(control + 52, count);
        const auto material = read(call + 116);
        const auto start = extra.data.stream.size();
        if (!material || read(material) != 0x30000006 || read(material + 12) != 0x6c068001 ||
            !extra.chain(material) || extra.data.stream.size() < start + 104) return false;
        // gsPacket_setTexture without relocation. The registers still
        // describe the actual size, filtering, mip levels and alpha.
        auto *gif = extra.data.stream.data() + start + 8;
        const auto tex = read(slot + 4), pal = read(slot + 8);
        for (unsigned i = 0; i < 5; ++i) {
            auto value = read<std::uint64_t>(tex + 16 + 8 * i);
            if (i == 0 || i == 2) value |= read<std::uint64_t>(pal + 16 + i * 4);
            renderer::store(gif + 16 * (i + 1), value);
        }
        return extra.chain(strips);
    }
};

} // namespace

namespace scenery {

// Model_draw takes the first inclusive range. Return its entry and whether
// we need a private draw. The player already sees every native packet, so
// adding a finer mesh over a coarse one would draw both silhouettes.
std::pair<Address, bool> level(Address first, unsigned count, float distance)
{
    if (!count || count > 3 || !bytes(first, 128 * count) || !(distance > 0) || !std::isfinite(distance)) return {};
    float limit = 0;
    Address last = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto entry = first + 128 * i;
        const float start = read<float>(entry + 48), finish = read<float>(entry + 52);
        if (!(start >= 0 && finish > start && finish >= limit && distance >= start)) return {};
        const auto mesh = read(entry + 4);
        if (!mesh || read(mesh) != 0x5f443349) return {};
        if (distance <= finish) return {entry, false};
        // If two ranges end together, only the first is visible at the cutoff.
        if (finish > limit) last = entry;
        limit = finish;
    }
    if (limit < 100 || limit >= 10000) return {};
    return {last, true};
}

// Read the same finest-level node that LodHndl_fillModelMtxArray would
// copy, without refreshing the animator or touching its scratch matrices.
Address pose(Address animator, unsigned level, unsigned node)
{
    if (level) {
        const auto lods = read(animator + 0x130);
        if (level > 2 || !bytes(lods, 16 * level)) return 0;
        const auto handle = lods + 16 * (level - 1), nodes = read(handle + 4);
        if (node >= read(handle) || node >= read(handle + 8) ||
            !bytes(nodes, (std::size_t(node) + 1) * 2)) return 0;
        node = read<std::uint16_t>(nodes + 2 * node);
        if (node == 0xffff) return 0; // no corresponding pose, the old scratch value may be stale
    }
    const auto first = read(animator + 0x70);
    if (node >= read(animator + 0xc4) || node >= read(animator + 0x6c) ||
        !bytes(first, (std::size_t(node) + 1) * 64)) return 0;
    return first + node * 64;
}

} // namespace scenery

namespace {

// The variable-length I3D records are nested tables with 16-byte entries.
// A single visit budget bounds the work even for cyclic or malformed files.
struct Plan {
    std::map<Material, std::vector<Piece>> distant;
    XMFLOAT4X4 camera_view{};
    Address slots = 0;
    unsigned count = 0;
    std::size_t colour_budget = 16u << 20;
    std::unordered_map<Address, Material> nearby;
    unsigned budget = 32768;
    unsigned pieces = 0;
    std::size_t remaining = 2u << 20;

    template<class Visit> void each(Address table, Visit visit)
    {
        const Address n = read(table + 4) & 0xffffff, first = read(table + 8);
        if (n > 2048 || !bytes(first, n * 16)) return;
        for (Address i = 0; i < n && budget; ++i) {
            --budget;
            visit(first + i * 16, i);
        }
    }

    void ranges(Address surfaces, Address group, const XMFLOAT4X4 &pose, bool extra, bool fog)
    {
        each(read(group + 8) + 16, [&](Address range, unsigned) {
            if (read<std::uint8_t>(read(range)) & 3) return;
            each(read(range + 8), [&](Address part, unsigned) {
                const Address item = read(part), index = read<std::uint16_t>(item + 12);
                if (index >= (read(surfaces + 4) & 0xffffff)) return;
                const Address surface = read(surfaces + 8) + 16 * index, layers = read(surface + 8);
                if ((read(layers + 4) & 0xffffff) != 1) return;
                const auto layer = read(layers + 8);
                const auto mat = read(layer), tracks = read(layer + 8);
                // Layer state also comes from colour and UV tracks, GS
                // overrides and texture matrices. Never borrow these.
                if (!tracks || !bytes(tracks, 64) || read(tracks) || read(tracks + 16) ||
                    (read(tracks + 52) & 0xffffff)) return;
                // Ordinary scenery uses a single CLAMP_1 setting. Both
                // its value and mask have to match, including zeroes.
                Address clamp = 0;
                if (read(tracks + 32)) {
                    const auto settings = read(read(tracks + 40));
                    clamp = read(settings);
                    if (!settings || !clamp || read<std::uint8_t>(settings + 4) != 1 ||
                        !bytes(clamp, 24) || read(clamp) != 8) return;
                }
                const auto label = name(read(surface + 12)), texture = name(read(mat + 24));
                if ((!label.starts_with("sortOff__") && !label.starts_with("sortOn__")) || texture.empty()) return;
                const unsigned number = read(mat + 28);
                if (number >= count || name(read(slots + number * 16), 32) != texture) return;
                Material key{label.starts_with("sortOn__"), fog, {}};
                // Use the current lighting and render pass, but supply this
                // layer's own texture. Exclude the names and texture index.
                const auto *info = bytes(mat, 56);
                if (!info) return;
                std::memcpy(key.attributes.data(), info, 20);
                std::memcpy(key.attributes.data() + 5, info + 32, 24);
                if (clamp) {
                    key.has_clamp = true;
                    std::memcpy(key.clamp.data(), bytes(clamp + 8, 16), 16);
                }
                const auto slot = read<std::uint8_t>(read(item + 8));
                if (slot >= 32) return;
                each(read(part + 8), [&](Address entry, unsigned) {
                    const auto data = read(entry), setup = read(data + 4), strips = read(read(data) + 4 * slot);
                    if (!setup || !strips) return;
                    if (!extra) {
                        nearby.emplace(setup, key);
                    } else if (pieces < 256) {
                        float depth = 0;
                        if (key.sorted) {
                            // i3d_queueRigidGroupSorted uses the origin of this mesh.
                            const auto mesh = read(entry + 8);
                            const auto local = read(mesh + 48);
                            if (!mesh || !local || !bytes(local, 64)) return;
                            const auto point = read<XMFLOAT4>(local + 48);
                            const auto position = XMVector3Transform(XMLoadFloat4(&point), XMLoadFloat4x4(&pose));
                            depth = XMVectorGetZ(XMVector3Transform(position, XMLoadFloat4x4(&camera_view)));
                            if (!std::isfinite(depth)) return;
                        }
                        distant[key].push_back({setup, strips, read(group), read<std::uint8_t>(data + 9), pose, number, depth, std::string(texture)});
                        ++pieces;
                    }
                });
            });
        });
    }

    struct Prop {
        Address mesh;
        XMFLOAT4X4 transform;
        bool fog;
    };
    std::vector<Prop> candidates;

    // Scene_draw has already updated the occluder outlines. A sphere
    // wholly behind any one outline stays hidden. Leave stale views alone.
    Address outlines = 0, last = 0;

    bool load_outlines(Address scene, Address camera)
    {
        const auto list = read(read(scene + 0x2c));
        if (!list || !bytes(list, 16)) return false;
        outlines = read(list);
        last = read(list + 4);
        if (outlines == last) return true;
        return ((read(list + 12) ^ read(camera + 4)) & 0x0fffffff) == 0 &&
               last > outlines && (last - outlines) % 4 == 0 && last - outlines <= 256 * 4 &&
               bytes(outlines, last - outlines);
    }

    bool hidden(Address p, FXMMATRIX world)
    {
        if (outlines == last || !read<std::uint8_t>(p + 0x32)) return false;
        const auto sphere = read<XMFLOAT4>(p + 0xc0);
        const auto centre = XMVector3Transform(XMLoadFloat4(&sphere), world);
        const float radius = sphere.w * std::max(1.f, XMVectorGetX(XMVector3Length(world.r[0])));
        for (auto i = outlines; i < last; i += 4) {
            if (!budget) return true;
            --budget;
            const auto outline = read(read(i) + 0x64);
            if (!outline) continue;
            const auto first = read(outline), end = read(outline + 4);
            if (first == end) continue;
            if (end < first || (end - first) % 16 || end - first > 64 * 16 || !bytes(first, end - first)) return true;
            bool behind = true;
            for (auto j = first; j < end; j += 16) {
                const auto plane = read<XMFLOAT4>(j);
                if (XMVectorGetX(XMVector4Dot(XMLoadFloat4(&plane), centre)) > -radius) {
                    behind = false;
                    break;
                }
            }
            if (behind) return true;
        }
        return false;
    }


    // Some scenes keep the distant version as a separate object. Only
    // extend the last object in a chain, never a gap between detail levels.
    bool replaced(Address begin, Address end, Address model, float limit, FXMMATRIX world) const
    {
        for (auto i = begin; i < end; i += 4) {
            const auto p = read(i);
            if (!p || p == model || !read(p + 0x40) || !read(p + 0x3c)) continue;
            const auto start = read<float>(read(p + 0x3c) + 48);
            if (!(std::abs(start - limit) <= limit * 0.01f)) continue;
            const auto origin = read<XMFLOAT4>(p + 0x80);
            if (XMVectorGetX(XMVector3LengthSq(world.r[3] - XMLoadFloat4(&origin))) <= 1) return true;
        }
        return false;
    }

    void model(Address p, const Camera &camera, Address begin, Address end)
    {
        // Scene_placeModels normally uses white light. A lit model needs
        // its own local light set, which the current pass cannot supply.
        if (!p || !bytes(p, 0x120) || read<std::uint64_t>(p + 0x20) != ~std::uint64_t{} ||
            read(p + 0x28) || read<std::uint8_t>(p + 0x33) || !read<std::uint8_t>(p + 0x30) || !read<std::uint8_t>(p + 0x35) ||
            read<float>(p + 0x38) != 1 || read(p + 0x10c) || read(p + 0x110) || !prop(name(p, 32))) return;
        const auto animator = read(p + 0xfc);
        if (!animator || !bytes(animator, 0x5a) || read(animator + 12)) return;
        const auto first = read(p + 0x3c);
        const auto transform = read<XMFLOAT4X4>(p + 0x50);
        const auto world = XMLoadFloat4x4(&transform);
        const auto [entry, extra] = scenery::level(first, read(p + 0x40), camera.distance(p, world));
        if (!entry) return;
        const auto mesh = read(entry + 4);
        const bool fog = read<std::uint8_t>(p + 0x34) != 0;
        if (!extra) {
            candidates.push_back({mesh, transform, fog});
            return;
        }
        if (replaced(begin, end, p, read<float>(entry + 52), world) || hidden(p, world)) return;

        // Continue the mesh visible at the cutoff to the camera's far plane.
        const auto live = read<std::uint8_t>(animator + 0x59) ? animator : 0;
        if (live && (!bytes(live, 0x144) || read(live + 8) != 1 || read(live + 0x140))) return;
        shapes(mesh, world, true, fog, live, (entry - first) / 128);
    }

    void shapes(Address mesh, FXMMATRIX world, bool extra, bool fog, Address live = 0, unsigned level = 0)
    {
        const auto root = read(mesh + 24), poses = read(read(mesh + 16) + 20);
        each(root + 48, [&](Address record, unsigned j) {
            const auto node = read(record + 8), toggle = read(node);
            if (toggle && !read<std::uint8_t>(toggle + 0x25)) return;
            each(node + 16, [&](Address shape, unsigned) {
                const auto ref = read(shape);
                if (!read<std::uint8_t>(ref + 8)) return;
                const Address index = read<std::uint16_t>(ref + 4);
                if (index >= (read(root + 36) & 0xffffff)) return;
                const Address group = read(read(root + 40) + index * 16 + 8) + 16;
                if (!read(group)) return;
                const auto matrix = live ? scenery::pose(live, level, j) : poses + j * 64;
                if (!matrix || (!live && !poses)) return;
                const auto local = read<XMFLOAT4X4>(matrix);
                const auto m = XMLoadFloat4x4(&local) * world;
                if (XMMatrixIsNaN(m) || XMMatrixIsInfinite(m) || !(XMVectorGetX(XMMatrixDeterminant(m)) > 0.0001f)) return;
                XMFLOAT4X4 pose;
                XMStoreFloat4x4(&pose, m);
                ranges(root, group, pose, extra, fog);
            });
        });
    }

    void load(Address scene, Address camera, Address db)
    {
        slots = read(db + 0x1c);
        count = read(db + 0x20);
        if (!slots || !count || count > 512 || !bytes(slots, 16 * count) || !read<std::uint64_t>(scene + 0x58)) return;
        Camera view;
        if (!view.load(camera) || !load_outlines(scene, camera)) return;
        XMStoreFloat4x4(&camera_view, view.view);
        const auto models = read(scene + 0x24), begin = read(models), end = read(models + 4);
        if (end <= begin || end - begin > 2048 * 4 || !bytes(begin, end - begin)) return;
        for (auto p = begin; p < end && budget; p += 4) model(read(p), view, begin, end);
        // Most views have no prop outside its cutoff. Only look through
        // the near geometry if there is something to draw with it.
        if (!distant.empty())
            for (const auto &prop : candidates) shapes(prop.mesh, XMLoadFloat4x4(&prop.transform), false, prop.fog);
    }

    void match(renderer::ListData &list, Address call, Pictures &pictures)
    {
        const auto source = nearby.find(read(call + 20));
        if (source == nearby.end()) return;
        const auto found = distant.find(source->second);
        if (found == distant.end()) return;
        // Depth-sorted strips keep their order across texture changes.
        // For opaque strips batching by image avoids repeated transfers.
        auto &all = found->second;
        if (found->first.sorted)
            std::stable_sort(all.begin(), all.end(), [](const Piece &a, const Piece &b) { return a.depth > b.depth; });
        else
            std::stable_sort(all.begin(), all.end(), [](const Piece &a, const Piece &b) { return a.index < b.index; });
        std::span<const Piece> rest(all);
        while (!rest.empty()) {
            const auto index = rest.front().index;
            const auto end = std::find_if(rest.begin(), rest.end(), [index](const Piece &part) { return part.index != index; });
            const auto parts = rest.first(static_cast<std::size_t>(end - rest.begin()));
            rest = rest.subspan(parts.size());
            const auto slot = slots + index * 16;
            // A later list may already have reused this texture slot.
            const auto label = name(read(slot), 32);
            if (std::ranges::any_of(parts, [&](const Piece &piece) { return piece.texture != label; })) continue;
            auto extra = std::make_shared<Extra>();
            extra->offset = list.stream.size();
            extra->image = pictures.get(slot, index, colour_budget);
            if (!extra->image) continue;
            bool ok = true;
            for (const auto &part : parts) {
                if (!part.write(*extra, call, slot)) {
                    ok = false;
                    break;
                }
            }
            const auto size = extra->data.stream.size();
            if (ok && size && size <= remaining) {
                remaining -= size;
                list.scenery.push_back(std::move(extra));
            }
        }
        distant.erase(found);
    }
};

#include "figures.inl"

} // namespace

struct Distance::Parts {
    inline static thread_local Parts *current;
    Jumps &jumps;
    Address watch, scene_switch, field_type, camera, database;
    Pictures pictures;
    figures::Frame figures;
    Address contexts = 0;
    Address scene = 0;
    std::uint64_t field = 0;
    Plan plan;
    unsigned scenes = 0, plans = 0, hits = 0;

    Parts(Jumps &j, const GameMap &map)
        : jumps(j), watch(map.places.here(0x2805b8)), scene_switch(map.places.here(0x635530)),
          field_type(map.places.here(0x6ade10)), camera(map.places.here(0x64943c)), database(map.places.here(0x64942c)) {}

    // Let the original pre-draw, including the flying monkeys and
    // their lamps, use the longer curve. Only borrow a detail range
    // for the duration of the frame that owns its models.
    Address shrink = 0;
    bool extended = false;
    std::array<Address, 7> observers{};
    const Function *draw_model = nullptr, *draw_shapes = nullptr;
    std::unordered_map<Address, Address> models;

    static void body(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        const auto body = static_cast<Address>(call.integers[0]);
        if (!bytes(body, 0x18)) return;
        const auto owner = read(body), puppet = read(body + 0x14);
        if (!bytes(owner, 0xd5) || read<std::uint8_t>(owner + 0xd4) || !bytes(puppet, 0xa0)) return; // giant
        const auto model = read(puppet + 0x1c);
        if (!bytes(model, 0xd0)) return;
        if (!p.extended) {
            if (read<float>(p.shrink) != 500 || read<float>(p.shrink + 4) != 800) return;
            *at<float>(p.shrink) = 1000;
            *at<float>(p.shrink + 4) = 1600;
            p.extended = true;
        }
        const auto levels = read(model + 0x3c);
        if (read(model + 0x40) == 2 && bytes(levels, 256) && read<float>(levels + 176) == 200 &&
            read<float>(levels + 180) == 800 && p.models.size() < 128) {
            p.models[model] = levels;
            *at<float>(levels + 180) = 1600;
        }
    }

    static void original_end(GameCall &call)
    {
        // New models must not permanently inherit the borrowed range.
        auto &p = *current;
        if (!p.extended) call.next = p.jumps.go_on(call.address());
        else {
            call.xmm0.lane[0] = std::bit_cast<unsigned>(800.f);
            call.next = GameCall::go_back;
        }
    }

    void restore_models()
    {
        for (const auto &[model, levels] : models)
            if (read(model + 0x3c) == levels && read(model + 0x40) == 2 &&
                read<float>(levels + 176) == 200 && read<float>(levels + 180) == 1600)
                *at<float>(levels + 180) = 800;
        models.clear();
        hardware.extra_model(false);
    }

    static void end_frame(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        p.restore_models();
    }

    // I3D builds packets from both ends of the frame buffer. Follow
    // only the extra draws through to the DMA chain of that frame.
    struct Space {
        Address low, high;
    };
    Space start{};
    GameStack *drawing_stack = nullptr;
    Address expected_mesh = 0;
    std::vector<Space> packets;
    static bool extra_packet(Address at)
    {
        for (const auto &part : current->packets)
            if (at >= part.low && at < part.high) return true;
        return false;
    }

    Space free_space() const
    {
        const auto buffer = read(database);
        return {read(buffer + 20) & 0x0fffffff, read(buffer + 24) & 0x0fffffff};
    }

    static void new_frame(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        if (kernel.in_interrupt()) return;
        p.expected_mesh = 0;
        p.figures.reset();
        p.pictures.verify = 32u << 20;
        p.drawing_stack = nullptr;
        p.packets.clear();
        p.start = {};
        hardware.extra_model(false);
    }

    static void matrix(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        const auto model = static_cast<Address>(call.integers[1]);
        if (kernel.in_interrupt()) return;
        p.expected_mesh = 0;
        p.figures.owner = 0;
        if (p.scene && read(model+0x40) >= 2 && bytes(model, 0x120) &&
            kernel.map().containing(static_cast<Address>(call.return_address)) == p.draw_model) {
            p.figures.owner = model;
            p.figures.scaled = call.integers[2] != 0;
            p.figures.stack = call.game_stack;
        }
        if (!call.integers[2] || !p.models.contains(model)) return;
        const auto levels = read(model + 0x3c);
        if (levels != p.models.at(model) || read(model + 0x40) != 2 ||
            read<float>(levels + 180) != 1600 ||
            kernel.map().containing(static_cast<Address>(call.return_address)) != p.draw_model) return;
        Camera view;
        if (!view.load(read(p.camera))) return;
        // Model_draw chooses a level by distance to the transformed
        // bounding sphere, divided by zoom. That is not the fade depth.
        const auto sphere = read<XMFLOAT4>(model + 0xc0);
        const auto world = read<XMFLOAT4X4>(model + 0x50);
        const auto center = XMVector3Transform(XMLoadFloat4(&sphere), XMLoadFloat4x4(&world));
        const float distance = XMVectorGetX(XMVector3Length(XMVector3Transform(center, view.view))) / view.zoom;
        if (!(distance > 800 && distance <= 1600)) return;
        p.expected_mesh = read(levels + 132);
        p.drawing_stack = call.game_stack;
    }

    // A matrix alone does not imply a draw. The matching shapes call
    // must have a pose, or clipping can return before the final sync.
    static void shapes(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        if (kernel.in_interrupt()) return;
        auto &f = p.figures;
        if (call.game_stack == f.stack) {
            const auto owner = std::exchange(f.owner, 0);
            const auto context = static_cast<Address>(call.integers[0]);
            if (f.pending) f.pending.reset(); // unexpected re-entry
            const auto main = owner ? read(read(p.contexts) + 40) : 0;
            const auto camera = main ? read(main + 0x834) : 0;
            if (owner && main && context && (context == main || (camera && read(context + 0x834) == camera)) &&
                kernel.map().containing(static_cast<Address>(call.return_address)) == p.draw_model) {
                f.collect(p.scene, owner, static_cast<Address>(call.integers[1]), read(p.database), context,
                          call.integers[2] != 0, f.scaled, p.pictures);
            }
        }
        if (call.game_stack != p.drawing_stack) return;
        const auto mesh = std::exchange(p.expected_mesh, 0);
        if (p.start.low) {
            // Abandon the discount on re-entry. Both waits run normally.
            hardware.extra_model(false);
            p.start = {};
            return;
        }
        if (!mesh || call.integers[1] != mesh || !call.integers[2] || !hardware.scratchpad_idle() ||
            kernel.map().containing(static_cast<Address>(call.return_address)) != p.draw_model) return;
        p.start = p.free_space();
        if (!p.start.low) return;
        hardware.extra_model(true);
    }

    static void sync(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        // Only watch the existing handoff. Never remove a wait or alter
        // the clock for a substitution in the private picture.
        auto &f = p.figures;
        if (f.pending && call.game_stack == f.stack && !kernel.in_interrupt() &&
            call.integers[0] == 0x1000d000 && !call.integers[1] && !call.integers[2] &&
            kernel.map().containing(static_cast<Address>(call.return_address)) == p.draw_shapes)
            f.close(p.free_space().low);
        // The model's last operation waits for channel 8. Its extra
        // transfers have already finished synchronously.
        if (!p.start.low || kernel.in_interrupt() || call.game_stack != p.drawing_stack ||
            call.integers[0] != 0x1000d000 || call.integers[1] || call.integers[2] ||
            kernel.map().containing(static_cast<Address>(call.return_address)) != p.draw_shapes) return;
        const auto first = p.start, last = p.free_space();
        p.start = {};
        if (hardware.extra_scratchpad() && hardware.scratchpad_idle()) {
            call.next = GameCall::go_back;
            call.rax = 0;
        }
        hardware.extra_model(false);
        if (!(first.low <= last.low && last.low <= last.high && last.high <= first.high)) return;
        if (first.low < last.low) p.packets.push_back({first.low, last.low});
        if (last.high < first.high) p.packets.push_back({last.high, first.high});
    }

    bool observe_monkeys(const GameMap &map)
    {
        contexts = map.places.here(0x649434);
        figures.tests = map.places.here(0x69a4a0);
        shrink = map.places.here(0x649d2c);
        if (!bytes(shrink, 8)) return false;
        draw_model = map.find(map.places.here(0x26831c));
        draw_shapes = map.find(map.places.here(0x3b45e8));
        if (!draw_model || !draw_shapes) return false;
        const std::array functions{0x310664u, 0x271ec4u, 0x26b5b4u, 0x413280u, 0x3b3f50u, 0x3b4010u, 0x3b45e8u};
        const std::array<Entry, 7> calls{body, original_end, matrix, sync, new_frame, end_frame, shapes};
        for (unsigned i = 0; i < functions.size(); ++i) {
            const auto here = map.places.here(functions[i]);
            if (!here || !map.find(here) || !(calls[i] == shapes ? ShapeWatch::available(jumps, here) : jumps.is_free(here)) || here == watch ||
                // body reads the incoming puppet and forwards the call
                // through go_on, including a mod's pre-draw adjustments.
                // The packet observers still require the original callees.
                (calls[i] != body && jumps.go_on(here) != map.find(here)->at) ||
                std::ranges::find(observers, here) != observers.end()) {
                tell("See farther: observer %u at %08x unavailable (free %d, original %d).", i, here, jumps.is_free(here),
                     here && map.find(here) && jumps.go_on(here)==map.find(here)->at);
                return false;
            }
            observers[i] = here;
        }
        for (unsigned i = 0; i < calls.size(); ++i) {
            if (calls[i] == shapes) ShapeWatch::set(jumps, observers[i], ShapeWatch::distance, shapes);
            else jumps.watch(observers[i], calls[i]);
        }
        jumps.renew(observers);
        return true;
    }

    static void begin(GameCall &call)
    {
        auto &p = *current;
        call.next = p.jumps.go_on(call.address());
        p.scene = read(read(p.scene_switch)) == p.field_type ? static_cast<Address>(call.integers[0]) : 0;
        p.field = hardware.fields();
        p.plan = {};
        if (p.scene) ++p.scenes;
    }

    static void returned(renderer::ListData &list, Address next)
    {
        auto &p = *current;
        if (hardware.fields() - p.field > 1) return;
        p.figures.returned(list, next);
        if (!p.scene && p.plan.distant.empty()) return;
        // vif_draw_queue: matrix CALL, setup CALL, four control quadwords,
        // material CALL, strips CALL. Borrow only the live pass and lighting.
        const Address call = next - 144;
        constexpr Address tag = 0x50000000;
        if (!bytes(call, 144) || read(call) != tag || read(call + 16) != tag || read(call + 32) != 0x10000004 ||
            read(call + 44) != 0x6c038000 || read(call + 112) != tag || read(call + 128) != tag) return;
        if (p.scene) {
            p.plan.load(p.scene, read(p.camera), read(p.database));
            p.scene = 0;
            if (p.plan.pieces) ++p.plans;
        }
        const auto before = list.scenery.size();
        p.plan.match(list, call, p.pictures);
        if (list.scenery.size() != before) ++p.hits;
    }
};

Distance::Distance() = default;
Distance::~Distance() { stop(); }

void Distance::start(Jumps &jumps)
{
    const auto &map = kernel.map();
    auto p = std::make_unique<Parts>(jumps, map);
    if (Parts::current || !p->watch || !map.find(p->watch) || !jumps.is_free(p->watch) ||
        !p->scene_switch || !p->field_type || !p->camera || !p->database || !p->observe_monkeys(map)) {
        tell("See farther unavailable for this game. Scene observer %08x, free %d, scene %08x field %08x camera %08x db %08x.",
             p->watch,jumps.is_free(p->watch),p->scene_switch,p->field_type,p->camera,p->database);
        return;
    }
    jumps.watch(p->watch, Parts::begin);
    jumps.renew({&p->watch, 1});
    Parts::current = p.get();
    parts_ = std::move(p);
    renderer::List::returned = Parts::returned;
    renderer::List::extra_packet = Parts::extra_packet;
}

void Distance::stop()
{
    if (!parts_) return;
    ShapeWatch::previous = nullptr;
    renderer::List::returned = nullptr;
    renderer::List::extra_packet = nullptr;
    parts_->restore_models();
    if (parts_->extended) {
        if (read<float>(parts_->shrink) == 1000) *at<float>(parts_->shrink) = 500;
        if (read<float>(parts_->shrink + 4) == 1600) *at<float>(parts_->shrink + 4) = 800;
    }
    for (auto address : parts_->observers) {
        if (address == parts_->draw_shapes->address)
            ShapeWatch::set(parts_->jumps, address, ShapeWatch::distance, nullptr);
        else parts_->jumps.stop_watching(address);
    }
    parts_->jumps.stop_watching(parts_->watch);
    tell("See farther: %u field scenes, %u with distant pieces, %u matched groups", parts_->scenes, parts_->plans, parts_->hits);
    const auto &figures = parts_->figures;
    tell("Full detail figures: %u far calls, %u built, %u empty, %u queued, %u linked, %u unbuilt, %u decoded, %u declined (worker counts at stop, including replays)",
         figures.attempts, figures.prepared, figures.empty, figures.queued, figures.linked, figures.attempts - figures.prepared,
         figures.tally->decoded.load(), figures.tally->declined.load());
    if (const auto errors = figures.tally->errors.load(std::memory_order_relaxed))
        tell("Full detail figures: %u decode exceptions included in declined", errors);
    Parts::current = nullptr;
    parts_.reset();
}
} // namespace ae3
