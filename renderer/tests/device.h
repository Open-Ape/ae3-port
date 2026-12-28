// Direct3D devices for the tests: none of them needs a window.
#pragma once

#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

inline void succeed(HRESULT result, const char* what) {
    if (FAILED(result)) throw std::runtime_error(std::string(what) + " failed: " + std::to_string(result));
}

// `card`: warp (drawing by the processor, the same on every PC), nvidia, amd, intel, or any for the first card.
inline ComPtr<ID3D11Device> make_device(const std::string& card, bool debug, std::string* name = nullptr) {
    ComPtr<IDXGIFactory1> factory;
    succeed(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    ComPtr<IDXGIAdapter1> adapter, chosen;
    const UINT vendor = card == "nvidia" ? 0x10DE : card == "amd" ? 0x1002 : card == "intel" ? 0x8086 : 0;
    for (UINT i = 0; card != "warp" && factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 desc;
        succeed(adapter->GetDesc1(&desc), "GetDesc1");
        if (chosen || desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE || (vendor && desc.VendorId != vendor)) continue;
        chosen = adapter;
        if (name) for (const auto* c = desc.Description; *c; ++c) *name += static_cast<char>(*c);
    }
    if (card != "warp" && !chosen) throw std::runtime_error("no such graphics card: " + card);
    if (card == "warp" && name) *name = "WARP";
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ComPtr<ID3D11Device> device;
    succeed(D3D11CreateDevice(chosen.Get(), chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr,
                              debug ? D3D11_CREATE_DEVICE_DEBUG : 0, &level, 1, D3D11_SDK_VERSION, &device, nullptr, nullptr),
            "D3D11CreateDevice");
    return device;
}

// Prints and counts what the debug layer has said since the last call. Without a debug layer it says nothing.
inline std::size_t messages(ID3D11Device* device, const char* only = nullptr) {
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&queue)))) return 0;
    std::size_t found = 0;
    for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        queue->GetMessage(i, nullptr, &size);
        std::vector<char> bytes(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        succeed(queue->GetMessage(i, message, &size), "GetMessage");
        const std::string text(message->pDescription);
        if (only ? text.find(only) == std::string::npos : message->Severity > D3D11_MESSAGE_SEVERITY_WARNING) continue;
        if (found++ < 20) std::printf("  debug layer: %s\n", text.c_str());
    }
    queue->ClearStoredMessages();
    return found;
}

// Everything made with a device holds a reference to it, so a leak shows even without the debug layer.
inline ULONG references(ID3D11Device* device) {
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    context->ClearState();
    context->Flush();
    context.Reset();
    device->AddRef();
    return device->Release();
}

// How many objects are left. Call it when only the device should be.
inline std::size_t objects_left(ID3D11Device* device) {
    ComPtr<ID3D11Debug> debug;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&debug)))) return 0;
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    context->ClearState();
    context->Flush();
    context.Reset();
    messages(device);
    debug->ReportLiveDeviceObjects(static_cast<D3D11_RLDO_FLAGS>(D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL));
    std::size_t left = 0;
    for (const auto* kind : {"Live ID3D11Texture2D", "Live ID3D11Buffer", "View", "Shader"}) {
        left += messages(device, kind);
        debug->ReportLiveDeviceObjects(static_cast<D3D11_RLDO_FLAGS>(D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL));
    }
    messages(device, "\n\n");
    return left;
}

// A picture to show something in, and its pixels.
struct Screen {
    ComPtr<ID3D11Texture2D> texture, copy;
    ComPtr<ID3D11RenderTargetView> view;
    UINT width, height;

    Screen(ID3D11Device* device, UINT w, UINT h) : width(w), height(h) {
        D3D11_TEXTURE2D_DESC desc{w, h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        succeed(device->CreateTexture2D(&desc, nullptr, &texture), "CreateTexture2D");
        succeed(device->CreateRenderTargetView(texture.Get(), nullptr, &view), "CreateRenderTargetView");
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        const float black[4]{};
        context->ClearRenderTargetView(view.Get(), black); // a new texture holds whatever was in that memory before, with WARP only now and then
        desc.Usage = D3D11_USAGE_STAGING, desc.BindFlags = 0, desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        succeed(device->CreateTexture2D(&desc, nullptr, &copy), "CreateTexture2D");
    }
    [[nodiscard]] std::vector<std::uint8_t> pixels(ID3D11Device* device) const {
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        context->CopyResource(copy.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped;
        succeed(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map");
        std::vector<std::uint8_t> all;
        for (UINT y = 0; y < height; ++y) {
            const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + std::size_t{y} * mapped.RowPitch;
            all.insert(all.end(), row, row + std::size_t{width} * 4);
        }
        context->Unmap(copy.Get(), 0);
        return all;
    }
};
