#include "../drawing_cost.h"
#include "replaced.h"

#include "bytes.h"
#include "shaders.h"
#include "textures.h"
#include "texels.h"

#include <dxgi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace renderer::d3d11 {
namespace {

struct OnCard {
    ComPtr<ID3D11ShaderResourceView> view;
};

[[nodiscard]] ComPtr<ID3D11ShaderResourceView> on_card(ID3D11Device* device, const FilePicture& picture) { // any thread
    constexpr DXGI_FORMAT formats[]{DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC7_UNORM};
    const D3D11_TEXTURE2D_DESC desc{picture.width, picture.height, picture.sizes, 1, formats[int(picture.packing)], {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    const auto* from = picture.data.data();
    for (std::uint32_t i = 0; i < picture.sizes; ++i) {
        const auto width = std::max(picture.width >> i, 1u), height = std::max(picture.height >> i, 1u);
        data.push_back({from, static_cast<UINT>(bytes_of(picture.packing, width, 1)), 0}); // of a packed one a row of blocks
        from += bytes_of(picture.packing, width, height);
    }
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    check(device->CreateTexture2D(&desc, data.data(), &texture), device, "texture");
    check(device->CreateShaderResourceView(texture.Get(), nullptr, &view), device, "view");
    return view;
}

// The device can be used by several threads at once, unlike its context. Drivers of today make a texture beside the draws of another thread.
class CardOf final : public Replacements::Card {
public:
    explicit CardOf(ID3D11Device* device) : device_(device) {}
    std::shared_ptr<const void> make(const FilePicture& picture) override {
        auto made = std::make_shared<OnCard>();
        try {
            made->view = on_card(device_.Get(), picture);
        } catch (const DeviceLost& problem) {
            throw CardIsGone(problem.what());
        } catch (const NoRoom& problem) {
            throw CardIsFull(problem.what());
        }
        return made;
    }

private:
    ComPtr<ID3D11Device> device_;
};

// A quarter of the card's own memory. One that shares the memory of the processor says little or nothing about that.
[[nodiscard]] std::uint64_t room_on(ID3D11Device* device) {
    constexpr std::uint64_t least = 256u << 20;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&description))) return least;
    return std::max<std::uint64_t>(description.DedicatedVideoMemory / 4, least);
}

} // namespace

Replaced::Replaced(Pipeline& pipeline, std::shared_ptr<Replacements> replacements) : pictures(std::move(replacements)), pipeline_(pipeline) {
    auto* const device = pipeline.device.Get();
    for (int i = 0; i < 16; ++i) {
        const auto& shader = shaders::draw_replaced[i / 4][i / 2 % 2][i % 2];
        check(device->CreatePixelShader(shader.code, shader.size, nullptr, &shaders[i / 4][i / 2 % 2][i % 2]), device, "pixel shader");
    }
    const D3D11_BUFFER_DESC desc{sizeof(ReplacedConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    check(device->CreateBuffer(&desc, nullptr, &constants_), device, "buffer");
    pictures->use(device, std::make_shared<CardOf>(device), room_on(device));
}

void Replaced::make_slanted() {
    if (slanted) return;
    auto* const device = pipeline_.device.Get();
    check(device->CreatePixelShader(shaders::slanted_replaced, sizeof shaders::slanted_replaced, nullptr, &slanted), device, "pixel shader");
}

ID3D11ShaderResourceView* Replaced::view_of(const ReplacementPicture& picture) { return static_cast<const OnCard*>(picture.on_card.get())->view.Get(); }

void Replaced::bind(const ReplacedConstants& constants, ID3D11ShaderResourceView* game, ID3D11ShaderResourceView* reduced) {
    auto& context = *pipeline_.context.Get();
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context.Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), pipeline_.device.Get(), "Map");
    std::memcpy(mapped.pData, &constants, sizeof constants);
    context.Unmap(constants_.Get(), 0);
    context.PSSetConstantBuffers(1, 1, constants_.GetAddressOf());
    ID3D11ShaderResourceView* const views[]{game, reduced};
    context.PSSetShaderResources(4, 2, views);
}

ID3D11ShaderResourceView* Replaced::compare_smaller(const Loaded& large, std::span<Loaded* const> smaller, const Replacements::Colours& now, ReplacedConstants& to) {
    auto content = large.content;
    for (const auto* s : smaller) content = (content ^ s->content) * 0x9E3779B97F4A7C15u + 1;
    const std::array key{content, now.sum, std::uint64_t{now.expansion}};
    const auto* compared = known_.all.find(key);
    if (!compared) {
        DrawingStep timing(DrawingCost::texture);
        Compared c;
        for (int i = 0; i < 4; ++i) std::ranges::fill(c.pale[i], 1.0f), std::ranges::fill(c.haze[i], 0.0f);
        FilePicture reduced; // the large one, made smaller by the port as it does it with the picture
        {
            DrawingStep comparing(DrawingCost::sharpening);
            reduced.width = large.width, reduced.height = large.height;
            const auto count = std::size_t{large.width} * large.height;
            reduced.data.resize(count * 4);
            for (std::size_t i = 0; i < count; ++i) store(reduced.data.data() + i * 4, now.palette[large.texels[i]]);
            make_smaller(reduced, static_cast<std::uint32_t>(smaller.size()) + 1);

            const auto* mine = reduced.data.data() + count * 4;
            for (std::size_t level = 0; level < smaller.size(); ++level) {
                // How bright and how strong each channel is in both. A texel that nobody can see says nothing about colours. A line through pairs of texels would be
                // nearer to the game's picture, but some of these pictures have their stones at other places than the large one, and such a line makes one grey area of them.
                const auto& own = *smaller[level];
                const auto size = std::size_t{own.width} * own.height;
                std::uint64_t weights[2]{}, sums[2][4]{}, squares[2][4]{}; // the weights of colours, and of alpha
                for (std::size_t i = 0; i < size; ++i, mine += 4) {
                    const auto theirs = now.palette[own.texels[i]];
                    const std::uint32_t weight = 1 + std::min<std::uint32_t>(mine[3], theirs >> 24);
                    for (int channel = 0; channel < 4; ++channel) {
                        const std::uint32_t w = channel == 3 ? 1 : weight, values[2]{mine[channel], theirs >> channel * 8 & 0xFF};
                        for (int k = 0; k < 2; ++k) sums[k][channel] += w * values[k], squares[k][channel] += w * values[k] * values[k];
                    }
                    weights[0] += weight, weights[1] += 1;
                }
                for (int channel = 0; channel < 4; ++channel) {
                    constexpr double steady = 4; // a channel that is the same everywhere has no strength to compare, and then it stays as it is
                    double mean[2], strength[2];
                    for (int k = 0; k < 2; ++k) {
                        const auto all = static_cast<double>(weights[channel == 3]);
                        mean[k] = static_cast<double>(sums[k][channel]) / all;
                        strength[k] = std::sqrt(std::max(static_cast<double>(squares[k][channel]) / all - mean[k] * mean[k], 0.0) + steady);
                    }
                    const double pale = std::min(strength[1] / strength[0], 2.0);
                    c.pale[level + 1][channel] = static_cast<float>(pale), c.haze[level + 1][channel] = static_cast<float>(mean[1] - pale * mean[0]);
                }
            }
        }
        {
            DrawingStep uploading(DrawingCost::upload);
            c.reduced = on_card(pipeline_.device.Get(), reduced);
        }
        c.bytes = reduced.data.size();
        constexpr std::size_t most_bytes = 32u << 20; // of a scene all fit into that several times
        while (known_.all.size() && known_.bytes + c.bytes > most_bytes) known_.bytes -= known_.all.oldest().bytes, known_.all.drop_oldest();
        known_.bytes += c.bytes;
        compared = &(known_.all[key] = std::move(c));
    }
    static_assert(sizeof to.pale == sizeof compared->pale && sizeof to.haze == sizeof compared->haze);
    std::memcpy(to.pale, compared->pale, sizeof to.pale), std::memcpy(to.haze, compared->haze, sizeof to.haze);
    return compared->reduced.Get();
}

namespace {

void use_picture(Texels::Source& s, DrawConstants& c, const Texture& t, const CardWrap& across, const CardWrap& down, const PixelRect& read,
                 int width, int height, const ReplacementPicture* picture, std::uint32_t strongest) {
    // Where the card can keep a coordinate inside the picture as the game does it with the texture, the card's filter reads it, or else the shader does all of that by hand.
    static constexpr float everything = 1.0e9f;
    struct Axis {
        bool by_hand = true, repeat = false;
        float first = -everything, end = everything; // of the part that shows, in texels, if it is not all of the picture
        [[nodiscard]] bool all() const { return first == -everything; }
    };
    const auto fit = [](const CardWrap& card, int from, int to, int sent) -> Axis { // `from`, `to`: what the draw reads
        const int size = card.last + 1;
        if (!card.possible || to > sent) return {};
        if (card.repeat && size == sent) return {false, true};
        int first = card.first, end = std::min(size, sent);
        if (card.repeat) {
            if (from <= 0 && to >= size) return {};
            first = from, end = to; // it does not begin again in this draw
        }
        if (!first && end == sent) return {false, false}; // the card stops at the ends of the picture by itself
        return {false, false, static_cast<float>(first), static_cast<float>(end)};
    };
    const auto u = fit(across, read.x0, read.x1, width), v = fit(down, read.y0, read.y1, height);
    const bool by_hand = u.by_hand || v.by_hand;
    s.view = Replaced::view_of(*picture), s.finished = s.of_a_mod = true;
    s.repeat_u = u.repeat, s.repeat_v = v.repeat;
    s.simple = !by_hand && !t.texel_coordinates && t.linear && u.all() && v.all();
    c.inside[0] = u.first, c.inside[1] = v.first, c.inside[2] = u.end, c.inside[3] = v.end;
    c.to_unit[0] = 1.0f / static_cast<float>(width), c.to_unit[1] = 1.0f / static_cast<float>(height);

    auto& r = s.replacing;
    r.sent[0] = static_cast<float>(width), r.sent[1] = static_cast<float>(height);
    r.points = static_cast<float>(picture->factor), r.own_size = std::log2(r.points);
    r.full_alpha = static_cast<float>(strongest) / static_cast<float>(picture->full);
    r.by_hand = by_hand, r.whole_sizes = std::min<std::uint32_t>(std::countr_zero(picture->factor), picture->sizes - 1);
    // Which alpha can come out of it. By that a draw chooses how it blends, so it can be a little too much, but never too little.
    r.least_alpha = static_cast<float>(picture->lowest_alpha) * r.full_alpha, r.most_alpha = static_cast<float>(picture->highest_alpha) * r.full_alpha;
}

void alpha_range(Texels::Source& s) {
    const auto& r = s.replacing;
    constexpr float inexact = 1.0f / 64;
    s.lowest_alpha = static_cast<std::uint32_t>(std::clamp(r.least_alpha + 0.5f - inexact, 0.0f, 255.0f));
    s.highest_alpha = static_cast<std::uint32_t>(std::clamp(r.most_alpha + 0.5f + inexact, 0.0f, 255.0f));
}

} // namespace

bool Texels::replace_figure(Source& s, DrawConstants& c, const Texture& t, const TextureName& name, std::uint32_t top_alpha,
                            const CardWrap& across, const CardWrap& down, const PixelRect& read) {
    // The near mesh uses the top level. Its texture block is a snapshot number, never a GS address.
    const auto strongest = std::max(top_alpha, 128u);
    const auto* picture = replaced->pictures->figure(name, strongest, may_request);
    if (!picture) return false;
    use_picture(s, c, t, across, down, read, name.width, name.height, picture, strongest);
    take_smaller(c, t, 0);
    alpha_range(s);
    return true;
}

// A picture of a mod in the place of the texture, if there is one that has been read by now. It stands for what the game has sent at once. A draw can read less of that,
// and the texture can begin again before its end, or a draw reads more: then the picture ends in the middle, and the game's own texels go on around it.
bool Texels::replace(Source& s, DrawConstants& c, const Texture& t, Loaded& loaded, const CardWrap& across, const CardWrap& down,
                               const PixelRect& read, bool whole) {
    const bool indexed = is_indexed(t.format), four_bit = has_4bit_index(t.format);
    const auto palette = indexed ? palettes.row(t.palette, four_bit, t.use_alpha) : Palettes::Row{};
    const AlphaExpansion alpha{c.alpha_bits, t.alpha0, t.alpha1, t.black_is_clear};
    std::array<std::uint32_t, 256> expanded;
    const auto* colours = palette.colours; // as they are drawn
    if (colours && alpha.bits != 8) {
        std::ranges::transform(*colours, expanded.begin(), [&](std::uint32_t colour) { return alpha.expanded(colour); });
        colours = &expanded;
    }
    Replacements::Colours now{{}, palette.sum, alpha.bits == 8 ? 0 : alpha.number()};
    if (colours) now.palette = std::span(*colours).first(four_bit ? 16 : 256);
    auto& pictures = *replaced->pictures;
    if (may_request && pictures.wants(*loaded.known, now.sum))
        if (const auto* const sent = mirror.picture(t.block, t.width64, t.format)) pictures.write_out(*loaded.known, now, sent->data);
    const auto* const picture = may_request ? pictures.find(*loaded.known, now) : pictures.shown(*loaded.known, now);
    if (!picture) return false;

    const int width = static_cast<int>(loaded.sent_width), height = static_cast<int>(loaded.sent_height);
    use_picture(s, c, t, across, down, read, width, height, picture, pictures.strongest_alpha(*loaded.known, now));
    auto& r = s.replacing;
    const auto smaller = r.by_hand ? Smaller{} : smaller_of(t, loaded, whole);
    take_smaller(c, t, smaller.count);
    if (smaller.count || read.x1 > width || read.y1 > height) {
        std::uint32_t least = loaded.lowest_alpha, most = loaded.highest_alpha;
        s.own = loaded.view.Get();
        if (const auto* const f = textures.finished(loaded, smaller.all(), palette.colours, palette.sum, alpha, true))
            s.own = f->view.Get(), least = f->lowest_alpha, most = f->highest_alpha;
        r.least_alpha = std::min(r.least_alpha, static_cast<float>(least)), r.most_alpha = std::max(r.most_alpha, static_cast<float>(most));
    }
    if (smaller.count) s.reduced = replaced->compare_smaller(loaded, smaller.all(), now, r);
    alpha_range(s);
    return true;
}

} // namespace renderer::d3d11
