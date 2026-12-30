#include "../drawing_cost.h"
#include "work.h"

#include "bytes.h"
#include "plan.h"

#include <dxgi.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <tuple>

namespace renderer {

using namespace d3d11;

namespace {

// Some of Intel's cards lose the order of two small triangles in single pixels when the shader gives the factor of the target in a
// second output: the depth is that of the last one and the colour that of the one before. That happens within a draw and also from
// one draw to the next, but least where the triangles of a draw do not cover each other. Without a second output it does not happen.
[[nodiscard]] bool mixes_up_triangles(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
           SUCCEEDED(adapter->GetDesc(&description)) && description.VendorId == 0x8086;
}

// The three transparent passes on a pushable crate use the same four hand
// panels. Each panel has a strip of six triangles and two closing triangles
// at its ends. The strips repeat positions with fresh vertex indices.
[[nodiscard]] bool hand_marks(const Draw& d) {
    const auto& s = d.state;
    const auto& t = s.texture;
    if (d.indices.size() != 96 || d.vertices.size() != 54 || d.path != Path::program || d.scenery_only ||
        s.frame.page != 0 || s.frame.width64 != 8 || s.depth.test != DepthTest::greater_equal ||
        !s.blend.on || s.alpha_test.compare != Compare::never ||
        (s.alpha_test.fail != AlphaFail::colour_only && s.alpha_test.fail != AlphaFail::rgb_only) ||
        !t.on || !t.use_alpha || t.format != Format::P4 || t.levels ||
        !((t.log2_width == 7 && t.log2_height == 7) || (t.log2_width == 6 && t.log2_height == 5))) return false;
    for (std::size_t face = 0; face < 96; face += 24) {
        const auto same = [&](unsigned a, unsigned b) {
            const auto& x = d.vertices[d.indices[face + a]];
            const auto& y = d.vertices[d.indices[face + b]];
            return x.x == y.x && x.y == y.y && x.z == y.z;
        };
        if (!same(18, 17) || !same(19, 15) || !same(20, 9)) return false;
        // The last panel starts its closing triangle at a different corner.
        if (!(same(21, 8) && same(22, 0) && same(23, 2)) &&
            !(same(21, 0) && same(22, 2) && same(23, 8))) return false;
    }
    return true;
}

} // namespace

Direct3D11::Work::Work(std::shared_ptr<OfDevice> device, Memory& memory, unsigned scale, bool exact, Texels::Requests requests)
        : scale(static_cast<int>(scale)), exact_edges(exact && scale == 1), console_memory(memory), of_device(std::move(device)),
          pipeline(of_device->pipeline), replaced(of_device->replaced), mirror(memory, [this](auto pages) { targets.fetch(pages); }),
          targets(pipeline, mirror, scale, counts), textures(pipeline, mirror, counts, replaced ? replaced->pictures.get() : nullptr),
          palettes(pipeline, mirror, targets, scale, counts),
          texels_(this->scale, exact_edges, mirror, targets, textures, palettes, replaced ? &*replaced : nullptr, requests),
          mixes_up_triangles_(mixes_up_triangles(pipeline.device.Get())) {}

void Direct3D11::Work::draw(const Draw& d) {
    const auto& s = d.state;
    if (d.indices.size() < corners(d.kind) || s.depth.test == DepthTest::never) return;
    const bool triangles = d.kind == Kind::triangles;
    if (!triangles) shapes_.make(d);
    const std::span<const Vertex> vertices = triangles ? d.vertices : shapes_.vertices;
    std::span<const std::uint32_t> indices = triangles ? d.indices : shapes_.indices;
    const PixelRect clip{s.scissor.x0, s.scissor.y0, s.scissor.x1 + 1, s.scissor.y1 + 1};
    auto rect = intersection(bounds_of(vertices, indices, s), clip);
    rect.x1 = std::min<int>(rect.x1, s.frame.width64 * 64);
    if (rect.empty()) return;

    // Which steps, and what each one writes
    const bool no_alpha = s.frame.format == Format::C24;
    const auto only_written = [&](std::vector<Step> steps) {
        for (auto& step : steps) {
            step.depth &= s.depth.write;
            step.colour &= (s.frame.keep & 0xFFFFFF) != 0xFFFFFF;
            step.alpha &= !no_alpha && s.frame.keep >> 24 != 0xFF;
        }
        return steps;
    };
    auto steps = only_written(plan_steps(s));

    auto& frame = targets.get(s.frame.page, s.frame.width64, s.frame.format, false, rect.y1);
    const bool tests_depth = s.depth.test > DepthTest::always;
    Target* depth = nullptr;
    if (tests_depth || std::ranges::any_of(steps, &Step::depth)) {
        depth = &targets.get(s.depth.page, s.frame.width64, s.depth.format, true, frame.height);
        targets.make_equally_high(frame, *depth);
    }

    DrawConstants c{};
    std::uint32_t alpha = 0, lowest_alpha = 255;
    float lowest_q = 1;
    for (const auto& v : vertices) {
        alpha = std::max<std::uint32_t>(alpha, v.a), lowest_alpha = std::min<std::uint32_t>(lowest_alpha, v.a);
        lowest_q = std::min(lowest_q, v.q);
    }
    Texels::Source texture;
    const auto& t = s.texture;
    const bool textured = t.on && (triangles || d.kind == Kind::sprites); // the console model draws lines without
    if (textured) {
        texture = texels_.find(t, vertices, indices, d.kind == Kind::sprites, c, d.scenery.get());
        if (d.scenery && !texture.view) return;
        const auto from = texture.highest_alpha;
        if (t.use_alpha)
            lowest_alpha = std::min(255u, t.combine == Combine::modulate    ? texture.lowest_alpha * lowest_alpha >> 7
                                          : t.combine == Combine::highlight ? texture.lowest_alpha + lowest_alpha
                                                                            : texture.lowest_alpha);
        if (t.use_alpha)
            alpha = std::min(255u, t.combine == Combine::modulate    ? from * alpha >> 7
                                   : t.combine == Combine::highlight ? from + alpha
                                                                     : from);
    }

    // Where every pixel passes the alpha test there is none, and the card can drop hidden pixels before they are shaded.
    const auto reference = s.alpha_test.reference;
    if ((s.alpha_test.compare == Compare::greater_equal && lowest_alpha >= reference) ||
        (s.alpha_test.compare == Compare::greater && lowest_alpha > reference) ||
        (s.alpha_test.compare == Compare::not_equal && (lowest_alpha > reference || alpha < reference)))
        steps = only_written({Step{}});

    // Blending. A 24-bit frame has an alpha of 1.0 for everybody who asks.
    auto form = s.blend;
    if (form.factor == BlendFactor::target_alpha && no_alpha) form.factor = BlendFactor::fixed, form.fixed = 0x80;
    // The same alpha everywhere is a fixed factor. The card can multiply with that without help from the shader.
    if (form.on && form.factor == BlendFactor::source_alpha && lowest_alpha == alpha && alpha <= 0x80 && !form.only_high_alpha) {
        form.factor = BlendFactor::fixed, form.fixed = static_cast<std::uint8_t>(alpha);
        if (!alpha) form.a = form.b = BlendColour::zero;
    }
    const auto target_test = no_alpha ? TargetAlphaTest::off : s.target_alpha_test;
    if (form.on && form.factor == BlendFactor::target_alpha) targets.need(frame, rect); // to know its highest alpha
    // The highest one that this draw writes: bits of the old alpha that stay come on top of the new one
    const auto written_alpha = [&] {
        const auto kept = s.frame.keep >> 24;
        return std::min(255 - kept, s.set_alpha ? 255 : alpha) + std::min(kept, frame.highest_alpha);
    };
    auto highest_factor = form.factor == BlendFactor::source_alpha   ? alpha
                          : form.factor == BlendFactor::target_alpha ? frame.highest_alpha
                                                                     : form.fixed;
    // The second sprite of a draw can lie on the first one, and finds the alpha that this one has just written.
    if (form.factor == BlendFactor::target_alpha && d.indices.size() > corners(d.kind) && std::ranges::any_of(steps, &Step::alpha))
        highest_factor = std::max(highest_factor, written_alpha());
    // Most of a scene is solid and only blended because the state says so. Without blending it is exact, and faster.
    const bool solid = form.factor == BlendFactor::fixed && form.fixed == 0x80 && !form.only_high_alpha &&
                       form.a == BlendColour::source && form.b == BlendColour::target && form.d == BlendColour::target;
    if (solid) form.on = false;
    auto plan = plan_blend(form, highest_factor);
    const auto partly = [&](unsigned shift) { const auto k = s.frame.keep >> shift & 0xFF; return k != 0 && k != 0xFF; };
    // Cards differ by 1 when they blend. That adds up where a sprite mixes the last picture into the new one, over and
    // over, and there one copy is cheap. The low bits of 16-bit colours must not stay in the target either.
    const bool large = d.kind == Kind::sprites && d.indices.size() == 2 && rect.x1 - rect.x0 >= frame.width / 2 && rect.y1 - rect.y0 >= 128;
    if (plan.target != TargetFactor::zero && !plan.keeps_colour && (large || is_16bit(s.frame.format))) plan.by_shader = true;
    if (partly(0) || partly(8) || partly(16) || (partly(24) && !no_alpha) || (s.frame.keep & 0xFFFFFF) % 0x10101 != 0 ||
        ((s.frame.keep & 0xFF) != 0 && (s.frame.keep & 0xFF) != 0xFF)) {
        plan = {};
        plan.by_shader = true;
    }
    if (plan.keeps_colour)
        for (auto& step : steps) step.colour = false;
    std::erase_if(steps, [](const Step& step) { return !step.colour && !step.alpha && !step.depth; });
    if (steps.empty()) return;
    const bool writes_colour = std::ranges::any_of(steps, &Step::colour), writes_alpha = std::ranges::any_of(steps, &Step::alpha);
    const bool own_texture = texture.target == &frame;
    const bool reads_alpha = target_test != TargetAlphaTest::off || (form.on && form.factor == BlendFactor::target_alpha && writes_colour);
    const bool reads_colour = plan.by_shader && (writes_colour || writes_alpha);

    // One colour everywhere, or one depth
    if (d.kind == Kind::sprites && d.indices.size() == 2 && !textured && !form.on && !s.fog.on && !s.frame.keep && !no_alpha &&
        !is_16bit(s.frame.format) && target_test == TargetAlphaTest::off && s.depth.test <= DepthTest::always &&
        steps.size() == 1 && steps.front().pixels == Pixels::all && writes_colour == writes_alpha &&
        (!writes_colour || targets.can_clear(frame, rect)) && (!steps.front().depth || targets.can_clear(*depth, rect))) {
        const auto& v = vertices[indices.front()];
        if (writes_colour) {
            const auto part = [](unsigned value) { return static_cast<float>(value) / 255; };
            const auto written = s.set_alpha ? v.a | 128u : v.a;
            const float colour[4]{part(v.r), part(v.g), part(v.b), part(written)};
            targets.need(frame, rect, true);
            pipeline.context->ClearRenderTargetView(frame.colour_view.Get(), colour);
            frame.changed(true, true);
            frame.highest_alpha = rect.y1 >= frame.used_height ? written : std::max(frame.highest_alpha, written);
            targets.drawn(frame, rect);
        }
        if (steps.front().depth) {
            targets.need(*depth, rect, true);
            pipeline.context->ClearDepthStencilView(depth->depth_view.Get(), D3D11_CLEAR_DEPTH, std::min(static_cast<float>(v.z) / 4294967296.0f, 1.0f), 0);
            depth->changed(true, true);
            targets.drawn(*depth, rect);
        }
        ++counts.draws;
        return;
    }

    // Bring the targets up to date, unless nothing of them is left
    const bool sprite = d.kind == Kind::sprites && d.indices.size() == 2 && target_test == TargetAlphaTest::off && s.depth.test == DepthTest::always;
    const bool replaces = sprite && s.alpha_test.compare == Compare::always;
    const bool solid_frame = !s.frame.keep && !no_alpha && plan.target == TargetFactor::zero && !reads_colour && !reads_alpha && !own_texture;
    const bool replaces_frame = replaces && solid_frame;
    // Some cutscenes copy their picture with a sprite that fails the alpha test everywhere and writes all four channels all the same. Nothing is left of the old pages
    // there either. They are still loaded if their alpha could raise the highest one of the picture, by which later draws choose how to blend: those choose as before.
    const bool overwrites = sprite && solid_frame && !depth && s.frame.format == Format::C32 &&
                            steps.size() == 1 && steps.front().pixels == Pixels::all && writes_colour && writes_alpha &&
                            (frame.highest_alpha == 255 || alpha == 255 || s.set_alpha) &&
                            vertices.back().x != 0xFFFF && vertices.back().y != 0xFFFF;
    if (writes_colour || writes_alpha || reads_alpha) targets.need(frame, rect, replaces_frame || overwrites);
    if (depth) targets.need(*depth, rect, replaces && steps.front().depth);

    c.offset[0] = static_cast<float>(s.offset_x >> 4), c.offset[1] = static_cast<float>(s.offset_y >> 4);
    c.to_clip[0] = 2.0f / static_cast<float>(frame.width), c.to_clip[1] = 2.0f / static_cast<float>(frame.height);
    // The console model cuts coordinates to sixteenths. That is only right for as many pixels as the game has.
    c.texel_coordinates = !t.texel_coordinates ? 0 : scale == 1 ? 2 : 1;
    c.texel_rounding = triangles ? 1.0f / 64 : 0.5f + 1.0f / 128; // a little more than the model, because the card's
                                                                  // interpolation is not exact
    c.smooth_colour = s.smooth && triangles ? 1 : d.kind == Kind::lines ? 1 : 0;
    c.fog_on = s.fog.on, c.fog_colour[0] = s.fog.r, c.fog_colour[1] = s.fog.g, c.fog_colour[2] = s.fog.b;
    c.alpha_compare = std::uint32_t(s.alpha_test.compare), c.alpha_reference = s.alpha_test.reference;
    c.target_alpha_test = std::uint32_t(target_test);
    c.factor_kind = std::uint32_t(form.factor), c.factor_fixed = form.fixed;
    c.set_alpha = s.set_alpha, c.sixteen_bit = is_16bit(s.frame.format);
    c.source_one = plan.source_one, c.source_factor = plan.source_factor;
    c.rounding = std::uint32_t(plan.rounding);
    c.blend_rounding = plan.combining == Combining::target_minus_source ? 1.0f : -1.0f;
    c.only_high_alpha = form.only_high_alpha;
    c.blend_form[0] = std::uint32_t(form.a), c.blend_form[1] = std::uint32_t(form.b), c.blend_form[2] = std::uint32_t(form.d);
    c.blend_form[3] = form.on;

    const bool plain = texture.simple && lowest_q > 1.0e-8f && c.smooth_colour && t.combine == Combine::modulate &&
                       !s.set_alpha && !c.sixteen_bit && !reads_colour && !reads_alpha;
    const bool ordinary = plain && t.use_alpha;
    // Only solid surfaces of the world. Beside the holes of a fence or of leaves lie colours that nobody should see, water and shadows are mixed
    // with what is below them, and beside a region of a texture, or a picture that the card has drawn, lies something else.
    const bool solid_pixels = plan.target == TargetFactor::zero && steps.size() == 1 && steps.front().pixels == Pixels::all &&
                              (texture.lowest_alpha >= 0x80 || !t.use_alpha);
    const bool surface = plain && solid_pixels && triangles && d.path == Path::program && !texture.target &&
                         t.u.mode <= Wrap::clamp && t.v.mode <= Wrap::clamp;
    const bool filter = slanted && surface;
    c.ordinary = filter ? slanted : ordinary;

    // The game copies its 512-wide draw buffer at page zero to the display
    // (DrawingThread::draw). Leave other destinations and small views alone.
    if (farther && surface && tests_depth && texture.reductions && !texture.of_a_mod &&
        s.frame.page == 0 && s.frame.width64 == 8 && s.frame.format == Format::C32 &&
        (s.scissor == Scissor{0, 0, 511, 447} || s.scissor == Scissor{0, 0, 511, 511}))
        c.last_level = 0;

    // One run of triangles, or several if they cover each other and need to see what the ones before have done
    std::vector<std::pair<UINT, UINT>> runs{{0, static_cast<UINT>(indices.size())}};
    const bool copies = reads_colour || reads_alpha || own_texture;
    const auto factor_from = [&](const Step& step) {
        const bool multiplies = step.colour && !plan.by_shader && (plan.target == TargetFactor::factor || plan.target == TargetFactor::one_minus_factor);
        if (!multiplies || form.factor == BlendFactor::fixed) return FactorFrom::constant;
        if (!step.alpha) return FactorFrom::alpha;
        // Nearly every draw of a scene that blends also writes its alpha, and that is the factor. Up to 1.0 one number is enough for both.
        return form.factor == BlendFactor::source_alpha && !s.set_alpha && alpha <= 0x80 ? FactorFrom::written_alpha : FactorFrom::second_output;
    };
    if (reads_colour || (reads_alpha && writes_alpha) || steps.size() > 1 || (mixes_up_triangles_ && factor_from(steps.front()) == FactorFrom::second_output)) {
        ordered_.assign(indices.begin(), indices.end());
        runs = split_into_runs(layers_, vertices, ordered_);
        indices = ordered_;
    }

    UINT first_index;
    const auto* send = vertices.data();
    if ((slanted || farther) && triangles && hand_marks(d)) {
        // The board and the mark round their depths separately. Allow two
        // depth units in the player's upload only. This pass tests depth
        // without writing it, so the board still hides the far-side marks.
        auto& raised = shapes_.vertices;
        raised.assign(vertices.begin(), vertices.end());
        for (auto& v : raised) v.z = std::min(v.z, UINT32_MAX - 2) + 2;
        send = raised.data();
    }
    const auto first_vertex = pipeline.add_vertices(send, static_cast<UINT>(vertices.size()), sizeof(Vertex));
    auto* to = pipeline.begin_indices(static_cast<UINT>(indices.size()), first_index);
    // Direct3D takes the colour of a flat triangle from its first corner, the GS from its last.
    for (std::size_t i = 0; i + 3 <= indices.size(); i += 3) to[i] = indices[i + 2], to[i + 1] = indices[i], to[i + 2] = indices[i + 1];
    pipeline.end_indices();

    const auto set_targets = [&] {
        pipeline.set_targets(frame.colour_view.Get(), depth ? depth->depth_view.Get() : nullptr,
                             static_cast<UINT>(frame.width * scale), static_cast<UINT>(frame.height * scale));
    };
    pipeline.begin_draws();
    const D3D11_RECT scissor{rect.x0 * scale, rect.y0 * scale, rect.x1 * scale, rect.y1 * scale};
    pipeline.context->RSSetScissorRects(1, &scissor);
    set_targets();
    const auto set_step = [&](const Step& step) {
        c.keep_failing = step.pixels == Pixels::failing;
        c.alpha_compare = step.pixels == Pixels::all ? std::uint32_t(Compare::always) : std::uint32_t(s.alpha_test.compare);
        for (int i = 0; i < 4; ++i) c.keep[i] = s.frame.keep >> (i * 8) & 0xFF;
        const auto from = factor_from(step);
        c.alpha_is_factor = from == FactorFrom::alpha || from == FactorFrom::written_alpha;
        pipeline.set_constants(c);
        pipeline.set_blend(plan, step.colour, step.alpha, from, form.fixed);
        pipeline.set_depth(s.depth.test, step.depth, depth != nullptr);
        const bool tested = step.pixels != Pixels::all || target_test != TargetAlphaTest::off;
        const auto shader = !textured ? 0 : ordinary ? 4 : texture.finished ? 3 : is_indexed(t.format) ? 2 : 1;
        const int reads = reads_colour ? 2 : reads_alpha ? 1 : 0;
        const auto& shaders = texture.of_a_mod ? replaced->shaders[ordinary ? 3 : reads][tested] : pipeline.pixel_shaders[shader][reads][tested];
        const auto& slanting = texture.of_a_mod ? replaced->slanted : pipeline.slanted;
        pipeline.context->PSSetShader((filter ? slanting : shaders[from == FactorFrom::second_output]).Get(), nullptr, 0);
    };

    // A copy between two runs changes nothing but pixels: the textures stay where they are, and if there is only one step, everything else as well.
    bool first = true;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (copies) {
            auto part = rect;
            if (runs.size() > 1) part = intersection(bounds_of(vertices, indices.subspan(runs[r].first, runs[r].second), s), rect);
            else if (!reads_colour && !writes_alpha) // all of it, for the draws after this one
                part = bounds(rect, {0, 0, std::min(clip.x1, frame.width), std::min(clip.y1, frame.height)});
            if (own_texture) part = bounds(part, texture.read);
            if (part.empty()) continue;
            targets.refresh_copy(frame, part, reads_colour || own_texture);
        }
        if (first) {
            ID3D11ShaderResourceView* const texels = own_texture ? frame.copy_view.Get() : texture.view;
            const bool index_texture = textured && is_indexed(t.format) && !texture.target && !texture.finished;
            ID3D11ShaderResourceView* const views[4]{index_texture ? nullptr : texels, index_texture ? texels : nullptr,
                                                     textured && is_indexed(t.format) ? palettes.view() : nullptr,
                                                     copies ? frame.copy_view.Get() : nullptr};
            pipeline.context->PSSetShaderResources(0, 4, views);
            if (texture.finished) pipeline.set_wrapping(texture.repeat_u, texture.repeat_v);
            if (texture.of_a_mod) replaced->bind(texture.replacing, texture.own, texture.reduced);
        }
        for (const auto& step : steps) {
            if (first || steps.size() > 1) set_step(step);
            pipeline.context->DrawIndexed(runs[r].second, first_index + runs[r].first, static_cast<INT>(first_vertex));
            ++counts.draws;
        }
        first = false;
        frame.changed(writes_colour, writes_alpha);
    }

    if (writes_colour || writes_alpha) targets.drawn(frame, rect);
    if (writes_alpha) {
        const auto written = written_alpha();
        const bool everything = replaces_frame && rect.x0 <= 0 && rect.y0 <= 0 && rect.x1 >= frame.width && rect.y1 >= frame.used_height;
        frame.highest_alpha = everything ? written : std::max(frame.highest_alpha, written);
    }
    if (std::ranges::any_of(steps, &Step::depth)) targets.drawn(*depth, rect);
}

void Direct3D11::Work::copy(const Copy& c) {
    const auto from_blocks = blocks_of(c.from), to_blocks = blocks_of(c.to);
    const PixelRect all{c.from.x, c.from.y, c.from.x + c.from.width, c.from.y + c.from.height};
    auto source = texels_.in_target(c.from.format, c.from.block, c.from.width64, all);
    const bool colours = c.from.format == c.to.format && !is_indexed(c.to.format) && c.from.format != Format::C24;
    // What is read may just have been sent into a picture of the card, so that the memory has it. But if it goes into the middle of blocks that only the card
    // has, the memory would have to wait for these. The picture gets what has been sent, and the card copies.
    if (!source.target && colours && std::ranges::any_of(to_blocks, [&](BlockUse b) { return (mirror.missing(b.number) & b.torn) != 0; }))
        if (auto* const around = targets.around(c.from.format, c.from.block, c.from.width64, all)) source = texels_.inside(*around, c.from.format, c.from.block, c.from.width64, all);
    if (source.target && colours && c.to.block % blocks_in_page == 0) {
        auto& to = targets.get(c.to.block / blocks_in_page, c.to.width64, c.to.format, false, c.to.y + c.to.height);
        const PixelRect place{c.to.x, c.to.y, c.to.x + c.to.width, c.to.y + c.to.height};
        // Where the two cover each other the direction matters: see below. They can do so in one target or in two.
        const auto shared = [&] {
            std::array<bool, page_count> read{};
            for (const auto b : from_blocks) read[b.number / blocks_in_page] = true;
            return std::ranges::any_of(to_blocks, [&](BlockUse b) { return read[b.number / blocks_in_page]; });
        };
        if (&to != source.target && place.x1 <= to.width && !shared()) {
            targets.need(*source.target, source.read);
            targets.need(to, place, true);
            const auto at = [&](int v) { return static_cast<UINT>(v * scale); };
            const D3D11_BOX box{at(source.read.x0), at(source.read.y0), 0, at(source.read.x1), at(source.read.y1), 1};
            pipeline.context->CopySubresourceRegion(to.texture.Get(), 0, at(place.x0), at(place.y0), 0,
                                                    source.target->texture.Get(), 0, &box);
            ++counts.target_copies;
            to.highest_alpha = std::max(to.highest_alpha, source.target->highest_alpha);
            to.changed(true, true);
            targets.drawn(to, place);
            return;
        }
    }
    // Eight 4-bit pixels side by side are the same byte of eight 32-bit words, and two rows of blocks have all of them. So the game copies one colour of its
    // picture after the other into the alpha of another picture, which it then reads as one of 256 colours: this makes the picture behind its menus.
    const auto one_channel = [](const Area& a) { return a.format == Format::P4 && a.x % 8 == 0 && a.width == 8 && a.y % 16 == 0 && a.height % 16 == 0; };
    if (one_channel(c.from) && one_channel(c.to) && c.to.x / 8 % 4 == 3 && targets.copy_to_alpha(c.from.x / 8 % 4, from_blocks, to_blocks)) return;
    (void)mirror.read(from_blocks);
    copy_area(mirror.write(to_blocks), c);
}

// Games read small pictures back that they have just drawn, once for every picture. The card writes them out in its own
// time, and what is drawn later does not change them.
void Direct3D11::Work::start_download(const Area& from) {
    downloaded_.clear(), downloading_.reset();
    const auto blocks = blocks_of(from);
    const PixelRect all{from.x, from.y, from.x + from.width, from.y + from.height};
    const auto source = !is_indexed(from.format) ? texels_.in_target(from.format, from.block, from.width64, all) : Texels::Source{};
    if (!source.target) {
        downloaded_ = read_area(mirror.read(blocks), from);
        return;
    }
    targets.need(*source.target, source.read);
    targets.store(*source.target, source.read, download_);
    downloading_ = from;
}

std::vector<std::uint8_t> Direct3D11::Work::finish_download() {
    if (!downloading_) return std::exchange(downloaded_, {});
    const auto from = *std::exchange(downloading_, {});
    D3D11_MAPPED_SUBRESOURCE mapped;
    auto result = pipeline.context->Map(download_.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING) {
        ++counts.read_backs;
        DrawingStep timing(DrawingCost::idle);
        result = pipeline.context->Map(download_.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    }
    check(result, pipeline.device.Get(), "Map");
    const auto size = std::size_t{bits_in_transfer(from.format)} / 8;
    std::vector<std::uint8_t> data(std::size_t{from.width} * from.height * size);
    auto* to = data.data();
    for (std::uint32_t y = 0; y < from.height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + std::size_t{y} * mapped.RowPitch;
        for (std::uint32_t x = 0; x < from.width; ++x, to += size) {
            auto word = load<std::uint32_t>(row + std::size_t{x} * 4);
            if (size == 2) word = to_5551(word);
            std::memcpy(to, &word, size); // the lowest byte comes first, here as on the GS
        }
    }
    pipeline.context->Unmap(download_.Get(), 0);
    return data;
}

void Direct3D11::Work::show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look, bool one_field) {
    // Draws do not tell when the card is gone, so once for every picture it is asked.
    check(pipeline.device->GetDeviceRemovedReason(), pipeline.device.Get(), "the device");
    const auto& p = display.picture;
    if (!p.width || !p.height || !where.width || !where.height) return;
    const auto width64 = std::max<std::uint32_t>(p.width64, 1);
    const PixelRect all{p.x, p.y, p.x + p.width, p.y + p.height};
    auto source = texels_.in_target(p.format, p.block, width64, all);
    int factor = 1;
    if (source.target) {
        targets.need(*source.target, source.read);
        source.view = source.target->read_view.Get();
        factor = scale;
    } else {
        source.view = textures.get(p.format, p.block, width64, p.x + std::uint32_t{p.width}, p.y + std::uint32_t{p.height}, all).view.Get();
        source.read = all;
    }
    CopyConstants c{};
    const auto& r = source.read;
    c.step[0] = static_cast<float>(p.width * factor) / static_cast<float>(where.width);
    c.step[1] = static_cast<float>(p.height * factor) / static_cast<float>(where.height);
    const float right = std::round(display.right * static_cast<float>(where.width) / static_cast<float>(p.width));
    const float down = std::round(display.down * static_cast<float>(where.height) / static_cast<float>(p.height));
    c.first[0] = static_cast<float>(r.x0 * factor) - (static_cast<float>(where.x) + right) * c.step[0];
    c.first[1] = static_cast<float>(r.y0 * factor) - (static_cast<float>(where.y) + down) * c.step[1];
    c.inside[0] = r.x0 * factor, c.inside[1] = r.y0 * factor, c.inside[2] = r.x1 * factor - 1, c.inside[3] = r.y1 * factor - 1;
    c.samples = std::clamp(std::ceil(std::max(c.step[0], c.step[1])), 1.0f, 8.0f);
    pipeline.set_targets(to, nullptr, 1, 1); // show() sets the size
    c.field = display.second_field ? 1.0f : 0.0f, c.line = static_cast<float>(factor);
    auto kind = one_field ? CopyKind::show_field : c.samples == 1 ? CopyKind::enlarge : CopyKind::show;
    if (!look.usual()) {
        if (!one_field) c.field = -1;
        pipeline.set_look(look);
        kind = CopyKind::look;
    }
    pipeline.show(kind, source.view, c, where, right, down);
    pipeline.unbind();
}

} // namespace renderer
