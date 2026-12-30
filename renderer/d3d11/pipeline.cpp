#include "../drawing_cost.h"
#include "pipeline.h"

#include "shaders.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace renderer::d3d11 {

void check(HRESULT result, ID3D11Device* device, const char* what) {
    if (SUCCEEDED(result)) return;
    char text[96];
    std::snprintf(text, sizeof text, "Direct3D 11: %s failed: 0x%08lx", what, static_cast<unsigned long>(result));
    if (device->GetDeviceRemovedReason() != S_OK) throw DeviceLost(text);
    if (result == E_OUTOFMEMORY || result == static_cast<HRESULT>(0x887A000E)) throw NoRoom(text); // the second: DXGI_ERROR_REMOTE_OUTOFMEMORY
    throw std::runtime_error(text);
}

Pipeline::Pipeline(ID3D11Device* d) : device(d) {
    DrawingStep timing(DrawingCost::pipeline);
    if (d->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) throw std::runtime_error("Direct3D 11: needs feature level 11_0");
    d->GetImmediateContext(&context);
    check(d->CreateVertexShader(shaders::draw_vertex, sizeof shaders::draw_vertex, nullptr, &draw_vertex_), d, "vertex shader");
    check(d->CreateVertexShader(shaders::copy_vertex, sizeof shaders::copy_vertex, nullptr, &copy_vertex_), d, "vertex shader");
    for (int i = 0; i < 60; ++i) {
        const auto& shader = shaders::draw_pixel[i / 12][i / 4 % 3][i / 2 % 2][i % 2];
        check(d->CreatePixelShader(shader.code, shader.size, nullptr, &pixel_shaders[i / 12][i / 4 % 3][i / 2 % 2][i % 2]), d,
              "pixel shader");
    }
    for (int i = 0; i < 4; ++i) {
        D3D11_SAMPLER_DESC desc{};
        desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        desc.MaxLOD = D3D11_FLOAT32_MAX;
        desc.AddressU = i & 2 ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
        desc.AddressV = i & 1 ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
        desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        check(d->CreateSamplerState(&desc, &samplers_[i >> 1][i & 1]), d, "sampler state");
    }
    const std::pair<const unsigned char*, std::size_t> copies[]{
        {shaders::load_colour, sizeof shaders::load_colour}, {shaders::load_depth, sizeof shaders::load_depth},
        {shaders::store_colour, sizeof shaders::store_colour}, {shaders::store_depth, sizeof shaders::store_depth},
        {shaders::show, sizeof shaders::show}, {shaders::show_field, sizeof shaders::show_field}, {shaders::to_alpha, sizeof shaders::to_alpha},
        {shaders::enlarge, sizeof shaders::enlarge}, {shaders::look, sizeof shaders::look}};
    static_assert(std::size(copies) == std::extent_v<decltype(copy_pixel_)>);
    for (std::size_t i = 0; i < std::size(copies); ++i)
        check(d->CreatePixelShader(copies[i].first, copies[i].second, nullptr, &copy_pixel_[i]), d, "pixel shader");

    // The card reads the vertices as they came out of the packets.
    static_assert(sizeof(Vertex) == 32 && offsetof(Vertex, z) == 4 && offsetof(Vertex, r) == 8 && offsetof(Vertex, s) == 12 &&
                  offsetof(Vertex, u) == 24 && offsetof(Vertex, fog) == 28);
    const auto element = [](const char* name, DXGI_FORMAT format, UINT at) {
        return D3D11_INPUT_ELEMENT_DESC{name, 0, format, 0, at, D3D11_INPUT_PER_VERTEX_DATA, 0};
    };
    const D3D11_INPUT_ELEMENT_DESC elements[]{
        element("POSITION", DXGI_FORMAT_R16G16_UINT, 0), element("DEPTH", DXGI_FORMAT_R32_UINT, 4),
        element("COLOUR", DXGI_FORMAT_R8G8B8A8_UINT, 8), element("STQ", DXGI_FORMAT_R32G32B32_FLOAT, 12),
        element("UV", DXGI_FORMAT_R16G16_UINT, 24),      element("FOG", DXGI_FORMAT_R8G8_UINT, 28)};
    check(d->CreateInputLayout(elements, 6, shaders::draw_vertex, sizeof shaders::draw_vertex, &draw_layout_), d, "input layout");
    const auto place = element("POSITION", DXGI_FORMAT_R32G32B32A32_FLOAT, 0);
    check(d->CreateInputLayout(&place, 1, shaders::copy_vertex, sizeof shaders::copy_vertex, &copy_layout_), d, "input layout");

    draw_constants_ = buffer(sizeof(DrawConstants), D3D11_BIND_CONSTANT_BUFFER);
    copy_constants_ = buffer(sizeof(CopyConstants), D3D11_BIND_CONSTANT_BUFFER);

    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    check(d->CreateRasterizerState(&raster, &rasterizer_whole_), d, "rasterizer state");
    raster.ScissorEnable = TRUE;
    check(d->CreateRasterizerState(&raster, &rasterizer_), d, "rasterizer state");

    // On the GS, larger is nearer.
    const D3D11_COMPARISON_FUNC tests[]{D3D11_COMPARISON_NEVER, D3D11_COMPARISON_ALWAYS, D3D11_COMPARISON_GREATER_EQUAL,
                                        D3D11_COMPARISON_GREATER};
    for (int i = 0; i < 16; ++i) {
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable = i & 1;
        desc.DepthFunc = tests[i >> 2];
        desc.DepthWriteMask = i & 2 ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        check(d->CreateDepthStencilState(&desc, &depth_states_[i >> 2][i >> 1 & 1][i & 1]), d, "depth state");
    }
}

void Pipeline::make_slanted() {
    if (slanted) return;
    DrawingStep timing(DrawingCost::pipeline);
    check(device->CreatePixelShader(shaders::slanted, sizeof shaders::slanted, nullptr, &slanted), device.Get(), "pixel shader");
}

ComPtr<ID3D11Texture2D> Pipeline::texture(DXGI_FORMAT format, UINT width, UINT height, UINT bind, D3D11_USAGE usage) {
    DrawingStep timing(DrawingCost::texture);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width, desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = format;
    desc.Usage = usage;
    desc.BindFlags = bind;
    desc.CPUAccessFlags = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
    ComPtr<ID3D11Texture2D> made;
    check(device->CreateTexture2D(&desc, nullptr, &made), device.Get(), "texture");
    return made;
}

ComPtr<ID3D11Texture2D> Pipeline::finished_texture(const std::uint32_t* texels, UINT width, UINT height, UINT smaller) {
    DrawingStep timing(DrawingCost::upload);
    const D3D11_TEXTURE2D_DESC desc{width, height, smaller + 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE,
                                    D3D11_BIND_SHADER_RESOURCE, 0, 0};
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    for (UINT i = 0; i <= smaller; ++i) {
        const UINT w = std::max(width >> i, 1u), h = std::max(height >> i, 1u);
        data.push_back({texels, w * 4, 0});
        texels += std::size_t{w} * h;
    }
    ComPtr<ID3D11Texture2D> made;
    check(device->CreateTexture2D(&desc, data.data(), &made), device.Get(), "texture");
    return made;
}

ComPtr<ID3D11ShaderResourceView> Pipeline::readable(ID3D11Texture2D* texture, DXGI_FORMAT format) {
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    desc.Texture2D.MipLevels = 1;
    ComPtr<ID3D11ShaderResourceView> view;
    check(device->CreateShaderResourceView(texture, format == DXGI_FORMAT_UNKNOWN ? nullptr : &desc, &view), device.Get(),
          "view");
    return view;
}

ComPtr<ID3D11Buffer> Pipeline::buffer(UINT size, UINT bind) {
    D3D11_BUFFER_DESC desc{size, D3D11_USAGE_DYNAMIC, bind, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ComPtr<ID3D11Buffer> made;
    check(device->CreateBuffer(&desc, nullptr, &made), device.Get(), "buffer");
    return made;
}

// The card may still read what was put in before, so new data goes behind it, and into fresh memory at the end.
UINT Pipeline::place(ComPtr<ID3D11Buffer>& ring, UINT& used, UINT& size, UINT bytes, UINT alignment, UINT bind, void*& to) {
    if (bytes > size) {
        size = std::max(bytes * 2, 4u << 20);
        ring = buffer(size, bind);
        used = size;
    }
    used = (used + alignment - 1) / alignment * alignment;
    const bool fits = used + bytes <= size;
    if (!fits) used = 0;
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context->Map(ring.Get(), 0, fits ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &mapped),
          device.Get(), "Map");
    to = static_cast<std::uint8_t*>(mapped.pData) + used;
    const auto at = used;
    used += bytes;
    return at / alignment;
}

UINT Pipeline::add_vertices(const void* data, UINT count, UINT size) {
    void* to;
    const auto first = place(vertices_, vertices_used_, vertices_size_, count * size, size, D3D11_BIND_VERTEX_BUFFER, to);
    std::memcpy(to, data, std::size_t{count} * size);
    context->Unmap(vertices_.Get(), 0);
    const UINT stride = size, offset = 0;
    context->IASetVertexBuffers(0, 1, vertices_.GetAddressOf(), &stride, &offset);
    return first;
}

std::uint32_t* Pipeline::begin_indices(UINT count, UINT& first) {
    void* to;
    first = place(indices_, indices_used_, indices_size_, count * 4, 4, D3D11_BIND_INDEX_BUFFER, to);
    return static_cast<std::uint32_t*>(to);
}

void Pipeline::end_indices() {
    context->Unmap(indices_.Get(), 0);
    context->IASetIndexBuffer(indices_.Get(), DXGI_FORMAT_R32_UINT, 0);
}

void Pipeline::begin_draws() {
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(draw_layout_.Get());
    context->VSSetShader(draw_vertex_.Get(), nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, draw_constants_.GetAddressOf());
    context->PSSetConstantBuffers(0, 1, draw_constants_.GetAddressOf());
    context->RSSetState(rasterizer_.Get());
}

void Pipeline::set_targets(ID3D11RenderTargetView* colour, ID3D11DepthStencilView* depth, UINT width, UINT height) {
    // A texture cannot be read and drawn at the same time, not even for the moment between two calls.
    ID3D11ShaderResourceView* const nothing[4]{};
    context->PSSetShaderResources(0, 4, nothing);
    context->OMSetRenderTargets(1, &colour, depth);
    const D3D11_VIEWPORT view{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    context->RSSetViewports(1, &view);
    width_ = width, height_ = height;
}

void Pipeline::set_constants(const DrawConstants& constants) {
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context->Map(draw_constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), device.Get(), "Map");
    std::memcpy(mapped.pData, &constants, sizeof constants);
    context->Unmap(draw_constants_.Get(), 0);
}

void Pipeline::set_blend(const BlendPlan& plan, bool colour, bool alpha, FactorFrom from, std::uint32_t constant) {
    const bool blends = plan.blends(colour);
    colour &= !plan.keeps_colour;
    const auto key = (blends ? 1u | unsigned(plan.target) << 1 | unsigned(plan.combining) << 3 : 0u) | unsigned(colour) << 5 |
                     unsigned(alpha) << 6 | (blends ? unsigned(from) << 7 : 0u);
    auto& state = blend_states_[key];
    if (!state) {
        D3D11_BLEND_DESC desc{};
        auto& b = desc.RenderTarget[0];
        b.BlendEnable = blends;
        constexpr D3D11_BLEND factors[4][4]{
            {D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_SRC1_COLOR, D3D11_BLEND_INV_SRC1_COLOR},
            {D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA},
            {D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_BLEND_FACTOR, D3D11_BLEND_INV_BLEND_FACTOR},
            {D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA}};
        constexpr D3D11_BLEND_OP operations[]{D3D11_BLEND_OP_ADD, D3D11_BLEND_OP_SUBTRACT, D3D11_BLEND_OP_REV_SUBTRACT};
        b.SrcBlend = D3D11_BLEND_ONE;
        b.DestBlend = blends ? factors[int(from)][int(plan.target)] : D3D11_BLEND_ZERO;
        b.BlendOp = blends ? operations[int(plan.combining)] : D3D11_BLEND_OP_ADD;
        // The GS never blends alpha. A factor of alpha / 128 times the constant is alpha / 255, which the target takes.
        b.SrcBlendAlpha = blends && from == FactorFrom::written_alpha ? D3D11_BLEND_BLEND_FACTOR : D3D11_BLEND_ONE;
        b.DestBlendAlpha = D3D11_BLEND_ZERO;
        b.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        b.RenderTargetWriteMask = static_cast<UINT8>((colour ? 7 : 0) | (alpha ? 8 : 0));
        DrawingStep timing(DrawingCost::pipeline);
        check(device->CreateBlendState(&desc, &state), device.Get(), "blend state");
    }
    const auto part = from == FactorFrom::written_alpha ? 128.0f / 255 : std::min(static_cast<float>(constant) / 128, 1.0f);
    const float parts[4]{part, part, part, part};
    context->OMSetBlendState(state.Get(), parts, ~0u);
}

void Pipeline::set_wrapping(bool repeat_u, bool repeat_v) {
    context->PSSetSamplers(0, 1, samplers_[repeat_u][repeat_v].GetAddressOf());
}

void Pipeline::set_depth(DepthTest test, bool write, bool there) {
    context->OMSetDepthStencilState(depth_states_[int(test)][write][there].Get(), 0);
}

void Pipeline::copy(CopyKind kind, ID3D11ShaderResourceView* from, std::span<const Quad> quads, float scale, bool colour, bool alpha) {
    CopyConstants constants{};
    constants.scale = scale;
    draw_quads(kind, from, quads, constants, colour, alpha);
}

void Pipeline::copy_to_alpha(int channel, ID3D11ShaderResourceView* from, std::span<const Quad> quads) {
    CopyConstants constants{};
    constants.channel = static_cast<float>(channel);
    draw_quads(CopyKind::to_alpha, from, quads, constants, false, true);
}

void Pipeline::set_look(const Look& look) {
    const auto part = [](unsigned value) { return static_cast<float>(std::min(value, 200u)) / 100; };
    const float values[]{part(look.brightness), part(look.contrast), part(look.colour), static_cast<float>(look.television)};
    if (!look_constants_) look_constants_ = buffer(sizeof values, D3D11_BIND_CONSTANT_BUFFER);
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context->Map(look_constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), device.Get(), "Map");
    std::memcpy(mapped.pData, values, sizeof values);
    context->Unmap(look_constants_.Get(), 0);
    context->PSSetConstantBuffers(1, 1, look_constants_.GetAddressOf());
}

void Pipeline::show(CopyKind kind, ID3D11ShaderResourceView* from, const CopyConstants& constants, const Rectangle& where, float right, float down) {
    const D3D11_VIEWPORT view{static_cast<float>(where.x) + right, static_cast<float>(where.y) + down, static_cast<float>(where.width),
                              static_cast<float>(where.height), 0, 1};
    context->RSSetViewports(1, &view);
    width_ = where.width, height_ = where.height;
    const Quad all{0, 0, static_cast<float>(where.width), static_cast<float>(where.height), 0, 0, 0, 0};
    draw_quads(kind, from, {&all, 1}, constants);
    if (kind == CopyKind::look) {
        ID3D11Buffer* none = nullptr;
        context->PSSetConstantBuffers(1, 1, &none);
    }
}

void Pipeline::draw_quads(CopyKind kind, ID3D11ShaderResourceView* from, std::span<const Quad> quads,
                          const CopyConstants& given, bool colour, bool alpha) {
    auto constants = given;
    constants.to_clip[0] = 2.0f / static_cast<float>(width_), constants.to_clip[1] = 2.0f / static_cast<float>(height_);
    D3D11_MAPPED_SUBRESOURCE mapped;
    check(context->Map(copy_constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), device.Get(), "Map");
    std::memcpy(mapped.pData, &constants, sizeof constants);
    context->Unmap(copy_constants_.Get(), 0);

    std::vector<float> corners;
    corners.reserve(quads.size() * 24);
    for (const auto& q : quads)
        for (const auto& [right, low] : {std::pair{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}})
            corners.insert(corners.end(), {right ? q.x1 : q.x0, low ? q.y1 : q.y0, right ? q.u1 : q.u0, low ? q.v1 : q.v0});
    const auto count = static_cast<UINT>(quads.size() * 6);
    const auto first = add_vertices(corners.data(), count, 16);

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(copy_layout_.Get());
    context->VSSetShader(copy_vertex_.Get(), nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(copy_pixel_[int(kind)].Get(), nullptr, 0);
    context->VSSetConstantBuffers(0, 1, copy_constants_.GetAddressOf());
    context->PSSetConstantBuffers(0, 1, copy_constants_.GetAddressOf());
    ID3D11ShaderResourceView* views[4]{};
    views[kind == CopyKind::load_colour || kind == CopyKind::load_depth ? 0 : kind == CopyKind::store_depth ? 2 : 1] = from;
    context->PSSetShaderResources(0, 4, views);
    context->RSSetState(rasterizer_whole_.Get());
    if (colour && alpha) context->OMSetBlendState(nullptr, nullptr, ~0u);
    else set_blend({}, colour, alpha, FactorFrom::alpha, 0);
    const bool depth = kind == CopyKind::load_depth;
    set_depth(DepthTest::always, depth, depth);
    context->Draw(count, first);
    ID3D11ShaderResourceView* const nothing[4]{};
    context->PSSetShaderResources(0, 4, nothing);
}

void Pipeline::unbind() {
    ID3D11ShaderResourceView* const nothing[6]{}; // with the two of Replaced::bind()
    context->PSSetShaderResources(0, 6, nothing);
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

} // namespace renderer::d3d11
