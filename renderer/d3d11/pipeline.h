// The objects of Direct3D that do not depend on the game: shaders, states, buffers that are filled again and again.
#pragma once

#include "plan.h"

#include "d3d11.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <map>
#include <span>
#include <tuple>

namespace renderer::d3d11 {

using Microsoft::WRL::ComPtr;

// Throws DeviceLost, NoRoom, or std::runtime_error for everything else.
void check(HRESULT result, ID3D11Device* device, const char* what);

// The same as in shaders/constants.hlsli.
struct DrawConstants {
    float offset[2], to_clip[2];
    float texture_size[2], texel_rounding, blend_rounding;
    std::uint32_t wrap_mode[2], filter_linear, texture_scale;
    std::int32_t wrap_region[4];
    std::int32_t origin[2];
    std::uint32_t palette_row, index_place;
    std::uint32_t combine, use_alpha, smooth_colour, texel_coordinates;
    std::uint32_t alpha_expansion[3], alpha_bits;
    std::uint32_t fog_colour[3], fog_on;
    std::uint32_t alpha_compare, alpha_reference, keep_failing, target_alpha_test;
    std::uint32_t factor_kind, factor_fixed, set_alpha, sixteen_bit;
    std::int32_t source_one, source_factor;
    std::uint32_t rounding, only_high_alpha;
    std::uint32_t blend_form[4];
    std::uint32_t keep[4];
    float inside[4];
    float to_unit[2];
    std::uint32_t alpha_is_factor, ordinary;
    float last_level, level_slope, level_offset;
    std::uint32_t whole_levels;
};
static_assert(sizeof(DrawConstants) == 16 * 16);

// Who tells the card's blending by how much it multiplies the target. A second output of the shader can always do it, but
// needs a shader that has one. `written_alpha` is the factor too, and the blending makes the alpha to write of it.
enum class FactorFrom : std::uint8_t { second_output, alpha, constant, written_alpha };

struct CopyConstants {
    float to_clip[2], scale, samples;
    float first[2], step[2];
    std::int32_t inside[4];
    float field, line, channel, unused;
};
static_assert(sizeof(CopyConstants) % 16 == 0);

struct Quad { // from a rectangle of the source to one of the target, in pixels
    float x0, y0, x1, y1;
    float u0, v0, u1, v1;
};

enum class CopyKind { load_colour, load_depth, store_colour, store_depth, show, show_field, to_alpha, enlarge, look };

class Pipeline {
public:
    explicit Pipeline(ID3D11Device* device);

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    [[nodiscard]] ComPtr<ID3D11Texture2D> texture(DXGI_FORMAT format, UINT width, UINT height, UINT bind,
                                                  D3D11_USAGE usage = D3D11_USAGE_DEFAULT);
    // One that never changes. `texels` in rows without gaps; behind them those of the smaller pictures, each half as large as the one before.
    [[nodiscard]] ComPtr<ID3D11Texture2D> finished_texture(const std::uint32_t* texels, UINT width, UINT height, UINT smaller = 0);
    [[nodiscard]] ComPtr<ID3D11ShaderResourceView> readable(ID3D11Texture2D* texture,
                                                            DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN);

    void begin_draws();                // sets what all draws have in common
    void set_targets(ID3D11RenderTargetView* colour, ID3D11DepthStencilView* depth, UINT width, UINT height);
    void set_constants(const DrawConstants& constants);
    void set_blend(const BlendPlan& plan, bool colour, bool alpha, FactorFrom from, std::uint32_t constant);
    void set_wrapping(bool repeat_u, bool repeat_v); // of finished textures
    void set_depth(DepthTest test, bool write, bool there);
    // Puts data into the ring buffers and returns where the first element lies.
    UINT add_vertices(const void* data, UINT count, UINT size);
    [[nodiscard]] std::uint32_t* begin_indices(UINT count, UINT& first); // write the indices, then end_indices()
    void end_indices();

    void copy(CopyKind kind, ID3D11ShaderResourceView* from, std::span<const Quad> quads, float scale, bool colour = true, bool alpha = true);
    void copy_to_alpha(int channel, ID3D11ShaderResourceView* from, std::span<const Quad> quads);
    void set_look(const Look& look);
    void show(CopyKind kind, ID3D11ShaderResourceView* from, const CopyConstants& constants, const Rectangle& where, float right, float down); // moved by so many pixels
    void unbind(); // leaves nothing of ours bound

    ComPtr<ID3D11PixelShader> pixel_shaders[5][3][2][2]; // textured, target, tested, second output
    ComPtr<ID3D11PixelShader> slanted;                   // for solid surfaces in place of [4][0][0][0], once make_slanted() has been called
    void make_slanted();

private:
    void draw_quads(CopyKind kind, ID3D11ShaderResourceView* from, std::span<const Quad> quads,
                    const CopyConstants& constants, bool colour = true, bool alpha = true);
    [[nodiscard]] ComPtr<ID3D11Buffer> buffer(UINT size, UINT bind);
    UINT place(ComPtr<ID3D11Buffer>& ring, UINT& used, UINT& size, UINT bytes, UINT alignment, UINT bind, void*& to);

    ComPtr<ID3D11VertexShader> draw_vertex_, copy_vertex_;
    ComPtr<ID3D11PixelShader> copy_pixel_[9];
    ComPtr<ID3D11InputLayout> draw_layout_, copy_layout_;
    ComPtr<ID3D11Buffer> draw_constants_, copy_constants_, look_constants_, vertices_, indices_;
    UINT vertices_used_ = 0, vertices_size_ = 0, indices_used_ = 0, indices_size_ = 0;
    ComPtr<ID3D11SamplerState> samplers_[2][2];
    ComPtr<ID3D11RasterizerState> rasterizer_, rasterizer_whole_;
    ComPtr<ID3D11DepthStencilState> depth_states_[4][2][2];
    std::map<std::uint32_t, ComPtr<ID3D11BlendState>> blend_states_;
    UINT width_ = 0, height_ = 0;
};

} // namespace renderer::d3d11
