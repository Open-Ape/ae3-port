// Included by distance.cpp. Only the game thread follows these addresses.
// At the shapes watch the animator has produced its finest pose even when
// the game chose a smaller mesh. Build a separate list from that pose.
namespace figures {

using Quad = std::array<unsigned, 4>;
using Matrix = XMFLOAT4X4;
using Poses = std::vector<Matrix>;

Address physical_address(Address p)
{
    return (ram_second.contains(p) || ram_third.contains(p) || drawing_third.contains(p)) ? p & 0x0fffffff : p;
}

const std::uint8_t *resident(Address p, std::size_t size)
{
    p = physical_address(p);
    if (drawing_range.contains(p, size) && drawing_memory().contains(p, size)) return at<const std::uint8_t>(p);
    return bytes(p, size);
}

template<class T = Address> T get(Address p)
{
    const auto *src = resident(p, sizeof(T));
    return src ? renderer::load<T>(src) : T{};
}

Quad pair(std::uint64_t low, std::uint64_t high)
{
    return std::bit_cast<Quad>(std::array{low, high});
}

Matrix save(FXMMATRIX m)
{
    Matrix output;
    XMStoreFloat4x4(&output, m);
    return output;
}

XMMATRIX basis(FXMMATRIX m)
{
    XMMATRIX result = XMMatrixIdentity();
    for (unsigned i = 0; i < 3; ++i) result.r[i] = XMVector3Normalize(m.r[i]);
    return result;
}

bool valid(FXMMATRIX m)
{
    return !XMMatrixIsNaN(m) && !XMMatrixIsInfinite(m) && std::abs(XMVectorGetX(XMMatrixDeterminant(m))) > 0.00000001f;
}

// Mark only ranges whose contents depend on the pose. The scenery list
// is shared by several replay workers. Neither endpoint is ever edited.
struct Sample {
    Address source;
    unsigned offset, count;
    bool normals;
    ShapeWatch::Upload upload;
    // Previous uploads may come from a native close-up. Only the
    // destination's offsets matter, but all sources must agree in order.
    bool matches(const Sample &other) const
    {
        return source == other.source && count == other.count && normals == other.normals;
    }
};
struct Pose {
    std::vector<Sample> spans;
    std::vector<float> data;
};

void transform(std::uint8_t *block, FXMMATRIX m)
{
    const auto rotation = basis(m);
    renderer::store(block, save(m));
    renderer::store(block + 64, save(XMMatrixInverse(nullptr, m)));
    renderer::store(block + 128, save(rotation));
    renderer::store(block + 176, save(XMMatrixTranspose(rotation)));
}

struct Picture final : renderer::Backend {
    struct Run {
        renderer::State state;
        Image image;
        std::size_t vertex, index, count, size;
    };
    std::vector<Run> runs;
    std::vector<renderer::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    const std::vector<Image> &images;
    explicit Picture(const std::vector<Image> &all) : images(all) {}

    void draw(const renderer::Draw &d) override
    {
        const auto &s = d.state;
        if (d.path != renderer::Path::program || d.kind != renderer::Kind::triangles ||
            s.depth.test <= renderer::DepthTest::always || vertices.size() + d.vertices.size() > 65536 ||
            indices.size() + d.indices.size() > 196608) throw std::runtime_error("unsupported figure draw");
        Image image;
        if (s.texture.on) {
            const auto &t = s.texture;
            if (!t.block || t.block > images.size()) throw std::runtime_error("figure texture");
            image = images[t.block - 1];
            const auto fits = [](const renderer::WrapAxis &axis, unsigned size) {
                if (axis.mode == renderer::Wrap::region_clamp) return axis.min <= axis.max && axis.max < size;
                if (axis.mode == renderer::Wrap::region_repeat) return !axis.max && axis.min + 1u == size;
                return true;
            };
            if (!image || (1u << t.log2_width) != image->width || (1u << t.log2_height) != image->height ||
                !fits(t.u, image->width) || !fits(t.v, image->height)) throw std::runtime_error("figure texture extent");
        }
        runs.push_back({s, image, vertices.size(), indices.size(), d.vertices.size(), d.indices.size()});
        vertices.insert(vertices.end(), d.vertices.begin(), d.vertices.end());
        indices.insert(indices.end(), d.indices.begin(), d.indices.end());
    }
    void upload(const renderer::Upload &) override { throw std::runtime_error("figure upload"); }
    void copy(const renderer::Copy &) override { throw std::runtime_error("figure copy"); }
    std::vector<std::uint8_t> download(const renderer::Area &) override { throw std::runtime_error("figure download"); }
    void load_palette(const renderer::PaletteLoad &) override {}
    void flush_textures() override {}
};

struct Tally {
    std::atomic<unsigned> decoded{}, declined{}, errors{};
};

struct Figure {
    std::shared_ptr<Tally> tally;
    Extra commands;
    std::vector<Image> images;
    std::shared_ptr<Pose> pose;
    std::shared_ptr<const Pose> previous;

    bool interpolate(renderer::ListData &out, float share) const
    {
        if (!previous || !pose || previous->data.size() != pose->data.size() ||
            !std::ranges::equal(previous->spans, pose->spans, &Sample::matches)) return false;
        const auto &stream = commands.data.stream;
        std::memcpy(out.stream.room(stream.size()), stream.data(), stream.size());
        out.stream.take(stream.size());
        std::size_t at = 0;
        for (const auto &s : pose->spans) {
            const auto *a = previous->data.data() + at, *b = pose->data.data() + at;
            auto *to = out.stream.data() + s.offset;
            if (!s.count) {
                // Use the same motion and discontinuity checks as the native
                // pose. Keep the entire current figure if any joint jumped.
                if (!interpolate_figure(a, b, share, to)) return false;
                at += 60;
            } else {
                if (share == 0) std::memcpy(to, a, s.count * 16);
                else for (unsigned i = 0; i < s.count; ++i) {
                    XMFLOAT4 x, y;
                    std::memcpy(&x, a + i*4, 16);
                    std::memcpy(&y, b + i*4, 16);
                    auto v = XMVectorLerp(XMLoadFloat4(&x), XMLoadFloat4(&y), share);
                    if (s.normals) v = XMVector3Normalize(v);
                    XMStoreFloat4(&y, v);
                    std::memcpy(to + 16*i, &y, 12);
                }
                at += s.count * 4;
            }
        }
        return true;
    }

    bool show(renderer::List &from, renderer::Vu1 &vu, renderer::Packets &gs) const
    {
        const auto *programs = dynamic_cast<const renderer::VectorPrograms *>(&vu);
        if (!programs || !gs.can_fork()) return false;
        renderer::List list;
        list.vif = from.vif;
        std::ranges::copy(from.vu1_data(), list.vu1_data().begin());
        Picture buffer(images);
        renderer::Packets packets(buffer, gs);
        renderer::VectorPrograms copy(*programs, list.vu1_data(), packets);
        copy.moved(true);
        try {
            renderer::ListData moving;
            const bool moved = from.share < 1 && interpolate(moving, from.share);
            if (moved) (void)list.run(moving, copy, packets);
            else (void)list.run(commands.data, copy, packets);
        } catch (const std::runtime_error &) {
            // The worker must not call tell(), which reads the game clock.
            tally->errors.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        // Decode the complete body before submitting a single strip.
        if (buffer.runs.empty() || !packets.complete()) return false;
        for (const auto &r : buffer.runs)
            if (!gs.same_frame(r.state.frame)) return false;
        gs.begin_figure();
        for (const auto &r : buffer.runs)
            gs.draw_scenery({renderer::Kind::triangles, renderer::Path::program, r.state,
                std::span(buffer.vertices).subspan(r.vertex, r.count), std::span(buffer.indices).subspan(r.index, r.size), true, r.image});
        return true;
    }
};

// A pair surrounds precisely one native strips CALL, never a camera,
// texture transfer, setup or another actor's draw from the sorted queue.
struct Edge final : renderer::Scenery {
    std::shared_ptr<const Figure> figure;
    std::uint64_t frame, bit;
    Edge(std::size_t at, std::uint64_t batch, std::uint64_t mask, std::shared_ptr<const Figure> first = {})
        : figure(std::move(first)), frame(batch), bit(mask) { offset = at; }
    void draw(renderer::List &from, renderer::Vu1 &vu, renderer::Packets &gs) const override
    {
        if (figure) {
            const bool drawn = figure->show(from, vu, gs);
            gs.figure_ready(frame, bit, drawn);
            auto &count = drawn ? figure->tally->decoded : figure->tally->declined;
            count.fetch_add(1, std::memory_order_relaxed);
        }
        gs.original_strip(frame, bit);
    }
};

struct Builder {
    Figure &out;
    Pictures &pictures;
    std::size_t &colour_budget, &stream_budget;
    Address db, ctx, model, animator, alpha_tests;
    unsigned budget = 16384;
    std::vector<Address> textures;
    unsigned layers = 0;
    bool pose_only = false;
    ShapeWatch::Upload binding{};

    Builder(Figure &f, Pictures &p, std::size_t &colours, std::size_t &streams,
            Address database, Address context, Address owner, Address tests)
        : out(f), pictures(p), colour_budget(colours), stream_budget(streams), db(database), ctx(context), model(owner), animator(read(owner + 0xfc)), alpha_tests(tests) {}

    template<class F> bool each(Address table, F visit)
    {
        const auto count = read(table + 4) & 0xffffff, start = read(table + 8);
        if (!bytes(table, 16) || count > 2048 || (count && !bytes(start, count * 16))) return false;
        for (unsigned i = 0; i < count; ++i) {
            if (!budget) return false;
            --budget;
            if (!visit(start + 16*i, i)) return false;
        }
        return true;
    }

    void put(const void *src, std::size_t n)
    {
        auto &stream = out.commands.data.stream;
        // Charge work as it is done. An unsupported layer may be the last
        // one in an otherwise complete model.
        if (n > stream_budget || n > (512u << 10) - stream.size()) throw std::length_error("figure stream");
        stream_budget -= n;
        std::memcpy(stream.room(n), src, n);
        stream.take(n);
    }

    // V4-32 to a fixed address or the next VIF buffer. A full command
    // block ends in zero. The single-command entry needs no terminator.
    void unpack(unsigned address, const void *src, unsigned n, unsigned start = 0)
    {
        const unsigned header[]{0x01000101, 0x6c000000 | (n << 16) | address};
        put(header, 8);
        put(src, n * 16);
        if (start) put(&start, 4);
    }

    void record(Address source, const void *src, unsigned count, bool normals = false)
    {
        if (!out.pose) return;
        auto &p = *out.pose;
        const auto offset = static_cast<unsigned>(out.commands.data.stream.size()) + (count ? 8 : 24);
        auto upload = binding;
        // The skin watch keys its stream by the start of the influences.
        if (count) upload.stream = read(source+0x58) | unsigned(normals);
        p.spans.push_back({source, offset, count, normals, upload});
        const unsigned n = count ? count * 4 : 60;
        const auto i = p.data.size();
        if (i + n > (512u << 10) / sizeof(float)) throw std::length_error("figure pose");
        p.data.resize(i + n);
        std::memcpy(p.data.data() + i, src, n * sizeof(float));
    }

    bool matrix(Address source, FXMMATRIX m)
    {
        if (!valid(m)) return false;
        Quad upload[16]{{400, 993, 978}};
        transform(reinterpret_cast<std::uint8_t *>(upload+1), m);
        record(source, upload+1, 0);
        if (!pose_only) unpack(0x8000, upload, 16, 0x14000008);
        return true;
    }

    // vertex_skinning: the last two influences preload the VU pipeline,
    // and LQC2/SQC2 ignore the low four bits of the byte offset.
    bool skin(Address part, Address remap, Address bind, const Poses &bones)
    {
        const auto positions = read(read(part + 0x48)), normals = read(read(part + 0x28));
        const auto count = read<std::uint16_t>(positions + 6);
        if (!count || count > 80 || read<std::uint16_t>(normals + 6) != count) return false;
        // Validate each whole array once before the inner influence loop.
        // Only the game thread has a live view of this memory.
        const auto *points = bytes(read(positions), count * 16);
        const auto *directions = bytes(read(normals), count * 16);
        if (!points || !directions) return false;
        XMFLOAT4 sums[80]{}, turns[80]{};
        if (!each(part + 0x50, [&](Address slot, unsigned) {
            const auto batch = read(slot);
            const auto bone = read<std::uint16_t>(batch + 4);
            const auto n = read<std::uint8_t>(batch + 6);
            const auto *weights = bytes(read(batch), n * 8);
            if (n <= 2 || !weights || !bytes(remap, 2 * (bone + 1)) || !bytes(bind, 64 * (bone + 1))) return false;
            const auto mapped = read<std::uint16_t>(remap + bone*2);
            if (mapped >= bones.size()) return false;
            const auto local = read<Matrix>(bind + bone*64);
            const auto m = XMLoadFloat4x4(&local) * XMLoadFloat4x4(&bones[mapped]);
            const auto rotation = basis(m);
            for (unsigned j = 0; j + 2 < n; ++j) {
                const auto k = renderer::load<unsigned>(weights + j * 8) >> 4;
                const auto w = renderer::load<float>(weights + j * 8 + 4);
                if (k >= count || !std::isfinite(w)) return false;
                const auto a = renderer::load<XMFLOAT4>(points + 16*k);
                const auto b = renderer::load<XMFLOAT4>(directions + 16*k);
                XMStoreFloat4(&sums[k], XMLoadFloat4(&sums[k]) + XMVector4Transform(XMVectorScale(XMLoadFloat4(&a), w), m));
                XMStoreFloat4(&turns[k], XMLoadFloat4(&turns[k]) + XMVector3TransformNormal(XMVectorScale(XMLoadFloat4(&b), w), rotation));
            }
            return true;
        })) return false;
        for (unsigned i = 0; i < count; ++i)
            if (!std::isfinite(sums[i].x) || !std::isfinite(sums[i].y) || !std::isfinite(sums[i].z)) return false;
        record(part, sums, count);
        if (!pose_only) unpack(476, sums, count);
        record(part, turns, count, true);
        if (!pose_only) unpack(556, turns, count);
        return true;
    }


    Address overrides() const { return read(read(model + 0x110)); }
    template<class F> void changes(unsigned slot, unsigned stride, F visit) const
    {
        const auto vector = read(overrides() + slot), begin = read(vector), end = read(vector+4);
        if (end <= begin || (end - begin) % stride || end - begin > 128*stride || !bytes(begin, end - begin)) return;
        for (auto p = begin; p < end; p += stride) visit(p);
    }

    bool texture(Address surface, Address material, std::vector<Quad> &block)
    {
        Address id = read(material + 28);
        changes(0x40, 64, [&](Address replacement) {
            if (read<int>(replacement + 44) > 0 || read<std::uint8_t>(replacement + 48) || id != read(replacement + 32)) return;
            const auto filter = name(replacement, 32);
            if (filter.empty() || filter == name(read(surface + 12))) id = read(replacement + 36);
        });
        if (id >= read(db+0x20) || id >= 512) return false;
        const auto slot = read(db+0x1c) + 16*id, tex = read(slot+4), pal = read(slot+8);
        auto i = std::ranges::find(textures, id);
        unsigned block_id = static_cast<unsigned>(i - textures.begin()) + 1;
        if (i == textures.end()) {
            Image snapshot = pictures.get(slot, id, colour_budget, true);
            if (!snapshot) return false;
            textures.push_back(id);
            out.images.push_back(std::move(snapshot));
        }
        // In the fork only, TBP is a one-based index into our immutable
        // snapshots. The palette is already applied. Do not load a GS CLUT.
        auto tex0 = read<std::uint64_t>(tex + 16) | read<std::uint64_t>(pal + 16);
        const auto tex2 = read<std::uint64_t>(tex + 32) | read<std::uint64_t>(pal + 24);
        tex0 = (tex0 & ~((63ull << 20) | 0x3fffull | (~0ull << 37))) | (tex2 & (63ull << 20)) | block_id;
        block.push_back(pair(tex0, 6));
        // Near characters use the original top level, retaining filtering.
        block.push_back(pair(read<std::uint64_t>(tex+24) & ~(7ull << 2), 0x14));
        return true;
    }

    void tests(Address m, std::vector<Quad> &block) const
    {
        const auto byte = [m](unsigned i) { return read<std::uint8_t>(m+i); };
        const auto fail = [](unsigned mode) { return mode == 15 ? 2 : mode == 16 ? 1 : mode == 24 ? 3 : 0; };
        const auto alpha = byte(0x2d), always = byte(0x33), dest = byte(0x35), depth = byte(0x2f);
        unsigned t = 2, z = 2;
        if (always) t = 1 | (fail(always) << 12);
        else if (alpha && alpha_tests) {
            const auto a = read<float>(m + 16) * 128;
            const auto ref = std::isfinite(a) ? static_cast<unsigned>(std::clamp(a, 0.f, 255.f)) : 0;
            t = 1 | ((read<std::uint8_t>(alpha_tests+alpha) & 7u) << 1) | (ref << 4) | (fail(byte(0x2c)) << 12);
        }
        if (dest == 9 || dest == 10) t |= dest == 9 ? 0xc000 : 0x4000;
        if (depth == 1 || depth == 2) z = depth-1;
        else if (depth == 19) z = 3;
        if (alpha || always || dest == 2 || dest == 9 || dest == 10 || depth == 1 || depth == 2 || depth == 19 || depth == 20)
            block.push_back(pair(t | 0x10000u | (z << 17), 0x47));
        if (const auto mode = read(m+0x24)) {
            unsigned blend = 0;
            switch (mode) {
            case 1: blend = 0x40; break;
            case 16: blend = 0x44; break;
            case 17: blend = 0x48; break;
            case 18: blend = 0x42; break;
            case 32: blend = 0x54; break;
            case 33: blend = 0x58; break;
            case 34: blend = 0x52; break;
            }
            block.push_back(pair(blend, 0x42));
        }
    }

    bool lighting(unsigned mode, Address lights, std::vector<Quad> &block) const
    {
        if (!mode) return true;
        if (mode > 2 || !resident(lights, 56)) return false;
        const auto num = get(lights + 16);
        auto dir = get(lights + 20);
        if (num > 16 || (num && !resident(dir, num * 32))) return false;
        for (unsigned i = 0; i < num; i += 4) {
            block.push_back({mode == 1 ? 57u : 102u});
            const auto index = block.size();
            block.resize(index + 7);
            for (unsigned j = 0; j < 4 && i+j < num; ++j, dir += 32) {
                Quad v = get<Quad>(dir);
                if (mode == 2) {
                    const auto d = std::bit_cast<XMFLOAT4>(v), eye = get<XMFLOAT4>(get(ctx+0x834) + 0x3e0);
                    XMFLOAT4 half;
                    XMStoreFloat4(&half, XMVector3Normalize(XMLoadFloat4(&d) + XMLoadFloat4(&eye)));
                    v = std::bit_cast<Quad>(half);
                }
                for (unsigned k = 0; k < 3; ++k) block[index+k][j] = v[k];
                block[index+3+j] = get<Quad>(dir+16);
            }
        }
        const unsigned rows[]{2,4,3,3}, codes[]{mode == 1 ? 200u : 264u, mode == 1 ? 410u : 530u, 700, 740};
        for (unsigned i = 0; i < 4; ++i) {
            const unsigned n = get(lights+24+i*8), start = get(lights+28+i*8);
            if (n > 16 || (n && !resident(start, n * rows[i] * 16))) return false;
            for (unsigned j = 0; j < n; ++j) {
                block.push_back({codes[i]});
                for (unsigned k = 0; k < rows[i]; ++k) {
                    const auto row = i == 1 && (k == 1 || k == 2) ? 3-k : k;
                    block.push_back(get<Quad>(start + (j*rows[i]+row)*16));
                }
            }
        }
        return true;
    }

    // The material writer samples these colour and UV curves at time zero.
    Quad key(Address p) const
    {
        const auto track = read(p+8);
        if (!track) return read<Quad>(read(p));
        const auto n = read<std::uint16_t>(track + 48);
        const auto keys = read(track + 40);
        if (!n || n > 4096 || !bytes(keys, n*4) || read<float>(keys) > 0) return read<Quad>(track + 16);
        unsigned i = 1;
        while (i < n && read<float>(keys + i*4) <= 0) ++i;
        return i == n ? read<Quad>(track) : read<Quad>(read(track+36) + 32*(i-1) + 16);
    }

    bool material(Address surface, Address layer, Address modifier, unsigned number)
    {
        const auto m = read(layer), tracks = read(layer+8), lights = get(ctx+0x82c);
        if (!bytes(m, 56) || !bytes(tracks, 64)) return false;
        const auto mode = read<std::uint8_t>(m + 0x32), face = read<std::uint8_t>(m + 0x30);
        const bool fog = get(ctx+0x830) != 0, textured = read<int>(m + 28) >= 0;
        std::vector<Quad> block(2);
        if (textured && !texture(surface, m, block)) return false;
        tests(m, block);
        if (read(tracks+32)) {
            const auto set = read(read(tracks+40)), entries = read(set);
            const auto n = read<std::uint8_t>(set+4);
            if (!bytes(entries, n*24) || n > 32) return false;
            for (unsigned i = 0; i < n; ++i) {
                const auto entry = entries + 24*i, reg = read(entry);
                if (reg != 8 && reg != 0x42 && reg != 0x47 && reg != 0x3b && reg != 0x14) return false;
                const auto context = ctx + 0x838 + 16*reg;
                const auto mask = read<std::uint64_t>(entry+16) | get<std::uint64_t>(context+8);
                block.push_back(pair((get<std::uint64_t>(context) & mask) | (read<std::uint64_t>(entry+8) & ~mask), reg));
            }
        }
        if (block.size() == 2) block.clear();
        else {
            block[0] = {17, static_cast<unsigned>(block.size()-1)};
            block[1] = pair(0x1000000000008000ull | (block.size()-2), 14);
        }
        block.push_back({400, mode == 2 ? 1016u : 1015u, 1012});
        const std::uint64_t flags = (face == 3 ? 5u : 13u) | (fog ? 0x60u : 0x40u) | (textured ? 16u : 0u);
        block.push_back(pair(0x4000400000008000ull | (flags << 47), 0x512a));
        const auto factor = textured ? 128.f : 255.f;
        block.push_back(std::bit_cast<Quad>(XMFLOAT4{factor, factor, factor, 128}));
        block.push_back(!mode ? std::bit_cast<Quad>(XMFLOAT4{1,1,1,1}) :
            read<std::uint8_t>(m+0x36) ? get<Quad>(lights) : std::bit_cast<Quad>(XMFLOAT4{0,0,0,1}));
        if (mode == 2) block.push_back(read<Quad>(m));
        if (number) block.push_back({350});
        if (!lighting(mode, lights, block)) return false;
        bool generated = false;
        if (!each(tracks+48, [&](Address entry, unsigned) {
            const auto item = read(entry);
            const unsigned target = read<std::uint8_t>(item+64), kind = read<std::uint8_t>(item+65);
            if (!target || !kind) return true;
            generated = true;
            if (kind == 2) {
                block.push_back({845});
                block.push_back(read<Quad>(item));
                block.push_back(read<Quad>(item+16));
                return true;
            }
            if (target > 2 || kind > 4) return false;
            auto transform_data = read<Matrix>(item);
            if (kind == 1) {
                const auto view = get<Matrix>(get(ctx+0x834) + 0xe0);
                auto axes = XMLoadFloat4x4(&view);
                axes.r[3] = XMMatrixIdentity().r[3];
                const auto reflection = read<Matrix>(kernel.map().places.here(0x7214e0));
                transform_data = save(axes * XMLoadFloat4x4(&reflection));
            }
            block.push_back({400,1010,1006});
            for (auto row : std::bit_cast<std::array<Quad,4>>(transform_data)) block.push_back(row);
            block.push_back({target == 1 ? (kind == 3 ? 801u : 800u) : (kind == 3 ? 923u : 920u), 1006});
            return true;
        })) return false;
        block.push_back({});
        if (block.size() > 220) return false;
        unpack(0x8000, block.data(), static_cast<unsigned>(block.size()), 0x14000001);
        block.clear();
        if (face == 1 || face == 2) block.push_back({360, std::bit_cast<unsigned>(face == 1 ? -1.f : 1.f)});
        else if (face == 3) block.push_back({1680});
        const auto colours = read(tracks+8);
        const bool tint = modifier && read<std::uint8_t>(modifier + 0x24);
        if (read(tracks) || tint) {
            auto mul = read(tracks) ? std::bit_cast<XMFLOAT4>(key(colours+16)) : XMFLOAT4{1,1,1,1};
            auto add = read(tracks) ? std::bit_cast<XMFLOAT4>(key(colours)) : XMFLOAT4{};
            if (tint) {
                auto by = read<XMFLOAT4>(modifier+16), plus = read<XMFLOAT4>(modifier);
                XMStoreFloat4(&mul, XMLoadFloat4(&mul) * XMLoadFloat4(&by));
                XMStoreFloat4(&add, XMLoadFloat4(&add) * XMLoadFloat4(&by) + XMLoadFloat4(&plus));
            }
            block.push_back({182});
            block.push_back(std::bit_cast<Quad>(mul));
            block.push_back(std::bit_cast<Quad>(add));
        }
        if (read(tracks+16)) {
            const auto uv = read(tracks+24);
            const auto offset = std::bit_cast<XMFLOAT4>(key(uv)), scale = std::bit_cast<XMFLOAT4>(key(uv+16));
            const auto angle = std::bit_cast<XMFLOAT4>(key(uv+32)).z;
            if (!scale.x || !scale.y) return false;
            auto twist = XMMatrixRotationZ(angle);
            twist.r[3] = XMVectorSet(0.5f, 0.5f, 0, 1);
            const auto t = XMMatrixTranslation((offset.x-.5f)/scale.x, (offset.y-.5f)/scale.y, 0) *
                           XMMatrixScaling(scale.x, scale.y, scale.z) * twist;
            block.push_back({905});
            for (auto row : std::bit_cast<std::array<Quad,4>>(save(t))) block.push_back(row);
        }
        block.push_back({generated ? 990u : 988u});
        block.push_back({0, (face == 3 ? 0x40224000u : 0x40264000u) |
                         (textured ? 0x80000u : 0u) | (fog ? 0x100000u : 0u)});
        block.push_back({});
        unpack(458, block.data(), static_cast<unsigned>(block.size()));
        ++layers;
        return true;
    }


    enum class Part { rigid, single, weighted };

    bool pieces(Address root, Address ref, Address group, Address range, Address modifier, Part kind, const Poses &bones)
    {
        if (out.pose) {
            // The native range call gets the first piece as argument 1.
            // A rigid group reuses one upload, keyed by its last range.
            binding.group = read(read(range+8)+8);
            out.pose->spans.back().upload.group = binding.group;
        }
        return each(read(range+8), [&](Address part, unsigned) {
            const auto item = read(part);
            const auto surface_id = read<std::uint16_t>(item+12);
            if (surface_id >= (read(root+4) & 0xffffff)) return false;
            const auto surface = read(root+8) + 16*surface_id, map = read(item+8);
            return each(read(part+8), [&](Address entry, unsigned) {
                const auto data = read(entry), attributes = read(entry+8);
                const unsigned count = read<std::uint8_t>(data+9);
                if (!data || !count || count > 80) return false;
                if (kind == Part::weighted) {
                    if (!skin(attributes, read(ref), read(read(group)), bones)) return false;
                } else if (!pose_only && !out.commands.chain(read(data+4), &stream_budget)) return false;
                if (pose_only) return true;
                // Native skinned ranges don't have a rigid sphere. Use a
                // conservative bound for the early cone-light rejection.
                const auto bounds = kind != Part::rigid
                    ? std::bit_cast<Quad>(XMFLOAT4{0,0,0,10000}) : read<Quad>(read(group));
                const Quad control[]{{400,1012,1010}, bounds, {0,0,0,count}, {21}, {}};
                unpack(0x8000, control, 5, 0x14000001);
                return each(read(surface+8), [&](Address layer, unsigned index) {
                    if (index >= 16 || !bytes(map+index,1)) return false;
                    const unsigned strip = read<std::uint8_t>(map+index);
                    if (strip == 255) return true;
                    if (strip >= 32 || !material(surface, layer, modifier, index)) return false;
                    if (!out.commands.chain(read(read(data)+4*strip), &stream_budget)) return false;
                    return true;
                });
            });
        });
    }

    bool mesh(Address owner, Address object, const Poses &bones, FXMMATRIX world)
    {
        const auto root = read(object+24);
        if (!root || read(object) != 0x5f443349) return false;
        return each(root+48, [&](Address record, unsigned node_index) {
            const auto node = read(record+8), toggle = read(node);
            if (toggle && !read<std::uint8_t>(toggle+0x25)) return true;
            return each(node+16, [&](Address shape, unsigned) {
                const auto ref = read(shape);
                if (!read<std::uint8_t>(ref+8)) return true;
                binding = {owner, object, ref, 0, 0};
                const auto id = read<std::uint16_t>(ref+4);
                if (id >= (read(root+36) & 0xffffff) || node_index >= bones.size()) return false;
                const auto record_id = read(root+40) + 16*id;
                const auto skinned = read(record_id+8), rigid = skinned+16;
                bool hidden = false;
                changes(0x4c, 48, [&](Address hide) {
                    if (!name(hide, 32).empty() && name(hide, 32) == name(read(record_id+12))) hidden = true;
                });
                if (hidden) return true;
                if (read(rigid)) {
                    if (!matrix(ref, XMLoadFloat4x4(&bones[node_index]) * world)) return false;
                    if (!each(read(rigid+8)+16, [&](Address range, unsigned) {
                        return pieces(root, ref, rigid, range, toggle, Part::rigid, bones);
                    })) return false;
                }
                if (!read(skinned)) return true;
                return each(read(skinned+8), [&](Address range, unsigned) {
                    const auto data = read(range);
                    const bool single = (read<std::uint8_t>(data+5) & 8) != 0;
                    XMMATRIX m = world;
                    if (single) {
                        const auto index = read<std::uint16_t>(read(data));
                        if (!bytes(read(ref), 2*(index+1))) return false;
                        const auto joint = read<std::uint16_t>(read(ref) + 2*index);
                        if (joint >= bones.size()) return false;
                        m = XMLoadFloat4x4(&bones[joint]) * world;
                    }
                    return matrix(range, m) && pieces(root, ref, skinned, range, toggle,
                        single ? Part::single : Part::weighted, bones);
                });
            });
        });
    }

    // Remoras inherit nodes by name. If the game has never drawn this
    // accessory it has no mapping yet. Build our own without updateAnim.
    bool attachment(Address impl, const Poses &body, FXMMATRIX world)
    {
        const auto object = read(read(impl+0x24)+4);
        const auto pose = read(object+16), root = read(object+24);
        const auto n = read(root+52) & 0xffffff;
        const auto defaults = read(pose+20);
        if (!n || n > 512 || !bytes(defaults, n*64)) return false;
        Poses joints(n);
        std::memcpy(joints.data(), bytes(defaults,n*64), n*64);
        const auto nodes = read(impl+0x3c);
        if (read<std::uint8_t>(impl+0x34) && read<std::uint16_t>(nodes) == body.size() && bytes(nodes, 2+body.size()*2)) {
            for (unsigned i = 0; i < body.size(); ++i) {
                unsigned j = read<std::uint16_t>(nodes+2+2*i);
                if (j < n) joints[j] = body[i];
            }
        } else {
            const auto names = read(pose+32), ids = read(pose+28), owner_names = read(animator+0xd0);
            const unsigned size = read<std::uint16_t>(pose + 0x2e);
            if (!owner_names || size > 512 || !bytes(names, size*4) || !bytes(ids, size*2)) return false;
            for (unsigned j = 0; j < size; ++j) {
                const unsigned index = read<std::uint16_t>(ids + 2*j);
                const auto label = name(read(names + 4*j));
                if (index >= n || label.empty()) continue;
                for (unsigned i = 0; i < body.size(); ++i) {
                    if (label != name(owner_names + 48*i,32)) continue;
                    joints[index] = body[i];
                    break;
                }
            }
        }
        return mesh(impl, object, joints, world);
    }

    bool prepare(Address object, const Poses &body, FXMMATRIX world)
    {
        if (!mesh(model, object, body, world) || (!pose_only && !layers)) return false;
        unsigned left = 16;
        for (Address link = read(model+0x10c); link;) {
            if (!left--) return false;
            const auto impl = read(link);
            if (!bytes(impl,64) || read(impl+32) != model) return false;
            if (read<std::uint8_t>(impl+0x35) && !attachment(impl, body, world)) return false;
            link = read(impl+0x28);
        }
        return true;
    }
};

struct Group {
    Address first, last;
    std::shared_ptr<Figure> figure;
    bool linked = false;
};

// A recycled model pointer alone is not an identity. Only pair adjacent
// frames of the same scene, mesh, animation storage and attachments.
struct Identity {
    Address scene, model, levels, object, animator, matrices, attachments, overrides;
    std::array<Address,8> name;
    auto operator<=>(const Identity &) const = default;
};
struct Endpoint {
    std::uint64_t field;
    Matrix world;
    unsigned joints;
    Poses near_bones;
    std::shared_ptr<const Pose> uploads;
};

struct Frame {
    std::shared_ptr<Tally> tally = std::make_shared<Tally>();
    Address tests = 0;
    std::size_t colours = 0, remaining = 0;
    std::map<Identity, Endpoint> before, now;
    ShapeWatch::Previous approaching;
    std::vector<Group> groups;
    std::shared_ptr<Figure> pending;
    Address owner = 0, first = 0;
    GameStack *stack = nullptr;
    unsigned attempts = 0, prepared = 0, linked = 0;
    unsigned empty = 0, queued = 0, tried = 0;
    std::uint64_t batch = 0;
    unsigned pending_group = 0;
    bool scaled = false;
    Address after_strip = 0, next_layer = 0;
    std::size_t strip_start = 0;

    void reset()
    {
        ShapeWatch::previous = nullptr;
        approaching.clear();
        before.swap(now);
        now.clear();
        ++batch;
        tried = 0;
        groups.clear();
        pending.reset();
        owner = first = after_strip = next_layer = 0;
        stack = nullptr;
        colours = 32u << 20;
        remaining = 8u << 20;
    }

    void approach(const Pose &prior)
    {
        // Native marks need their own matching near mesh on the first
        // close-up frame. The prior private pose lives until reset().
        std::size_t at = 0;
        for (const auto &s : prior.spans) {
            const unsigned n = s.count ? s.count * 4 : 60;
            const auto rows = std::span<const float>(prior.data).subspan(at, n);
            at += n;
            if (!s.upload.group) continue;
            const auto [it, fresh] = approaching.try_emplace(s.upload, rows);
            if (!fresh && (it->second.size() != n || std::memcmp(it->second.data(), rows.data(), n * sizeof(float))))
                it->second = {}; // an ambiguous upload has no previous partner
        }
        if (!approaching.empty()) ShapeWatch::previous = &approaching;
    }

    void collect(Address scene, Address model, Address mesh, Address db, Address context, bool animated, bool scaled, Pictures &pictures)
    {
        pending.reset();
        const auto levels = read(model+0x3c), n = read(model+0x40);
        if (n < 2 || n > 3 || !bytes(levels,128*n) || groups.size() >= 64) return;
        const auto object = read(levels+4);
        const bool close_up = mesh == object;
        const bool track = scene && ShapeWatch::between && now.size() < 64;
        if (close_up ? !track : (mesh != read(levels+132) && (n != 3 || mesh != read(levels+260)))) return;
        if (!object || !mesh || !remaining || !bytes(context,0x838)) return;
        if (!close_up) {
            ++attempts;
            if (tried >= 64) return;
            ++tried;
        }
        const auto transform_data = read<Matrix>(model+0x50);
        auto world = XMLoadFloat4x4(&transform_data);
        if (scaled) {
            const auto size = read<float>(model+0x38);
            for (unsigned i = 0; i < 3; ++i) world.r[i] = XMVectorScale(world.r[i], size);
        }
        if (!valid(world)) return;

        const auto animator = read(model+0xfc);
        const auto count = read(read(object+24)+52) & 0xffffff;
        const auto joints = animated ? read(animator+0xc4) : count;
        const auto matrices = animated ? read(animator+0x70) : read(read(object+16)+20);
        if (!count || count > joints || joints > 512 || !bytes(matrices,joints*64) ||
            (animated && (read(animator+8) != 1 || joints > read(animator+0x6c)))) return;
        Poses body(joints);
        std::memcpy(body.data(), bytes(matrices,joints*64), joints*64);
        const Identity key{scene, model, levels, object, animator, matrices, read(model+0x10c), read(model+0x110),
                           read<std::array<Address,8>>(model)};
        const auto field = hardware.fields();
        const Endpoint *last = nullptr;
        if (track) {
            const auto it = before.find(key);
            if (it != before.end() && it->second.joints == joints && field - it->second.field <= 1) {
                const auto old_world = XMLoadFloat4x4(&it->second.world);
                if (XMVectorGetX(XMVector3LengthSq(old_world.r[3] - world.r[3])) <= 900) last = &it->second;
            }
        }
        if (close_up) {
            if (last && last->uploads) approach(*last->uploads);
            // Native endpoint. Save only the small skeleton, without any
            // material, geometry or skinning pass while the model is close.
            now.insert_or_assign(key, Endpoint{field, save(world), joints, std::move(body), {}});
            return;
        }

        const auto start = read(db + 20) & 0x0fffffff;
        if (!resident(start, 16)) return;
        auto candidate = std::make_shared<Figure>();
        candidate->tally = tally;
        if (track) candidate->pose = std::make_shared<Pose>();
        Builder builder(*candidate, pictures, colours, remaining, db, context, model, tests);
        try {
            if (!builder.prepare(object, body, world)) return;
        } catch (const std::length_error &) { return; }
        if (!candidate->commands.data.stream.size()) return;
        if (track) {
            if (last && last->uploads) candidate->previous = last->uploads;
            else if (last && last->near_bones.size() == joints) {
                // The first coarse call after crossing the threshold.
                // Rebuild only the previous matrix and skin samples.
                Figure old;
                old.pose = std::make_shared<Pose>();
                Builder prior(old, pictures, colours, remaining, db, context, model, tests);
                prior.pose_only = true;
                try {
                    if (prior.prepare(object, last->near_bones, XMLoadFloat4x4(&last->world))) candidate->previous = old.pose;
                } catch (const std::length_error &) {} // keep the current endpoint
            }
            now.insert_or_assign(key, Endpoint{field, save(world), joints, {}, candidate->pose});
        }
        first = start;
        pending = std::move(candidate);
        ++prepared;
    }

    void close(Address last)
    {
        if (pending && first == last) ++empty;
        if (pending && first < last && resident(first, last-first)) {
            groups.push_back({first,last,std::move(pending)});
            ++queued;
        }
        pending.reset();
    }

    void returned(renderer::ListData &list, Address next)
    {
        if (groups.empty()) return;
        constexpr unsigned call = 0x50000000;
        // A material CALL immediately follows an 80-byte control upload
        // or the preceding layer's strips. Wait for RET before adding both
        // edges so a short or unrelated chain cannot strand the mask.
        if (next == after_strip && after_strip) {
            auto &g = groups[pending_group];
            if (strip_start < list.stream.size() && (list.scenery.empty() || list.scenery.back()->offset <= strip_start)) {
                list.scenery.push_back(std::make_shared<Edge>(strip_start, batch, 1ull << pending_group, g.linked ? nullptr : g.figure));
                list.scenery.push_back(std::make_shared<Edge>(list.stream.size(), batch, 0));
                Between::include_figure(list);
                if (!g.linked) ++linked;
                g.linked = true;
            }
            next_layer = next + 16;
            after_strip = 0;
            return;
        }
        if (get(next) != call || get(next-16) != call) return;
        if (next != next_layer && (get(next-96) != 0x10000004 || get(next-84) != 0x6c038000)) return;
        for (unsigned i = 0; i < groups.size(); ++i) {
            const auto &g = groups[i];
            if (next < g.first+16 || next+16 > g.last) continue;
            pending_group = i;
            after_strip = next+16;
            strip_start = list.stream.size();
            return;
        }
    }
};

} // namespace figures

