#pragma once

#include "geometry.h"
#include "replaced.h"
#include "targets.h"
#include "textures.h"

namespace renderer::d3d11 {

// How the card itself can keep a coordinate inside the texture as the GS does: by repeating all of it, or by clamping,
// which the shader does first. Not possible for a repeated part that does not begin at 0.
struct CardWrap {
    bool possible = true, repeat = false;
    int first = 0, last = 0; // texels
};

// Resolve a texture in the order in which a draw needs its target, its bytes and its palette.
class Texels {
public:
    enum class Requests { allow, shown_only };
    Texels(int size, bool exact, Mirror& memory, Targets& surfaces, Textures& images, Palettes& colours, Replaced* mods, Requests requests)
        : scale(size), exact_edges(exact), mirror(memory), targets(surfaces), textures(images), palettes(colours), replaced(mods),
          may_request(requests == Requests::allow) {}

    struct Source { // of the texels
        ID3D11ShaderResourceView* view = nullptr;
        Target* target = nullptr; // if the card has drawn them
        PixelRect read;           // the part that is read, in the target
        int x = 0, y = 0;         // where the texture begins in it
        std::uint32_t lowest_alpha = 0, highest_alpha = 0;
        bool reductions = false; // only for complete, unmodified chains
        bool finished = false; // the card's own filter reads it
        bool simple = false;   // and nothing else is to do with the coordinates
        bool repeat_u = false, repeat_v = false;
        bool of_a_mod = false; // a picture in the place of the texture, which is drawn with `replacing`
        ID3D11ShaderResourceView* own = nullptr;     // and the texture itself, where the picture does not cover all of it, or if the game has smaller pictures for it
        ID3D11ShaderResourceView* reduced = nullptr; // see Replaced::compare_smaller()
        ReplacedConstants replacing;
    };
    struct Spare { // whether a draw can do without the last column or line that it reads
        bool column, line;
    };
    [[nodiscard]] Source in_target(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) {
        auto* const target = target_at(format, block, width64, read);
        return target ? inside(*target, format, block, width64, read) : Source{};
    }
    [[nodiscard]] Source inside(Target& target, Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read, Spare spare = {false, false});
    [[nodiscard]] Source find(const Texture& t, std::span<const Vertex> vertices, std::span<const std::uint32_t> indices, bool sprites, DrawConstants& constants, const SceneryImage* scenery = nullptr);

private:
    [[nodiscard]] Target* target_at(Format format, std::uint32_t block, std::uint32_t width64, const PixelRect& read) const;
    struct Smaller { // pictures of a texture that the game itself has for the distance
        std::array<Loaded*, 3> pictures{};
        std::size_t count = 0;
        [[nodiscard]] std::span<Loaded* const> all() const { return std::span(pictures).first(count); }
    };
    [[nodiscard]] Smaller smaller_of(const Texture& t, const Loaded& loaded, bool whole);
    [[nodiscard]] bool replace(Source& s, DrawConstants& c, const Texture& t, Loaded& loaded, const CardWrap& across, const CardWrap& down, const PixelRect& read, bool whole);
    [[nodiscard]] bool replace_figure(Source& s, DrawConstants& c, const Texture& t, const TextureName& name, std::uint32_t top_alpha,
                                      const CardWrap& across, const CardWrap& down, const PixelRect& read);
    static void take_smaller(DrawConstants& c, const Texture& t, std::size_t count);

    const int scale;
    const bool exact_edges;
    Mirror& mirror;
    Targets& targets;
    Textures& textures;
    Palettes& palettes;
    Replaced* const replaced;
    const bool may_request;
};

} // namespace renderer::d3d11
