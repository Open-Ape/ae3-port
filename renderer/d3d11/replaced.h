// Pictures of mods in the place of the game's textures (replacements.h): what the card makes of them, the shaders that draw with them, and how the game's own smaller
// pictures differ from the large one. There is one only if somebody has given Direct3D11 such pictures, and nothing here runs for any other draw.
#pragma once

#include "by_use.h"
#include "pipeline.h"
#include "replacements.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace renderer::d3d11 {

struct Loaded;

// The same as in shaders/replaced.hlsli.
struct ReplacedConstants {
    float sent[2], points, own_size;
    float full_alpha, least_alpha, most_alpha;
    std::uint32_t by_hand, whole_sizes, unused[3];
    float pale[4][4], haze[4][4];
};
static_assert(sizeof(ReplacedConstants) == 176);

class Replaced {
public:
    // Several backends share the pictures of one device: those before and after a change of the scale, and the two of set_slanted().
    Replaced(Pipeline& pipeline, std::shared_ptr<Replacements> replacements);

    std::shared_ptr<Replacements> pictures;
    [[nodiscard]] static ID3D11ShaderResourceView* view_of(const ReplacementPicture& picture);

    ComPtr<ID3D11PixelShader> shaders[4][2][2]; // for a finished texture and each kind of target, and as the last one the short form; tested, second output
    ComPtr<ID3D11PixelShader> slanted;          // once make_slanted() has been called
    void make_slanted();

    // For the draws from now on. `game`, `reduced`: game_texture and reduced_texture in the shader, or null.
    void bind(const ReplacedConstants& constants, ID3D11ShaderResourceView* game, ID3D11ShaderResourceView* reduced);

    // The game paints its smaller pictures for the distance: they are the large one, mixed with the colour of the haze, and some are paler, clearer or more solid. For
    // each channel that is a line, and this gives the line of each smaller picture into constants.pale and .haze, from the second on. What comes back is the large one
    // with the smaller sizes that the port makes of it, for all that is no line. `now`: the colours as they are drawn.
    [[nodiscard]] ID3D11ShaderResourceView* compare_smaller(const Loaded& large, std::span<Loaded* const> smaller, const Replacements::Colours& now, ReplacedConstants& to);

private:
    struct Compared {
        float pale[4][4], haze[4][4];
        ComPtr<ID3D11ShaderResourceView> reduced;
        std::size_t bytes = 0;
    };
    struct Known {
        ByUse<std::array<std::uint64_t, 3>, Compared> all; // by the sums of all texels and of the palette, and how colours get their alpha
        std::size_t bytes = 0;
    };
    Pipeline& pipeline_;
    ComPtr<ID3D11Buffer> constants_;
    Known known_;
};

} // namespace renderer::d3d11
