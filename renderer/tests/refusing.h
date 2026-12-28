// A card that has no room any more, or is gone, for tests.
#pragma once

#include "check.h"

#include <d3d11.h>
#include <windows.h>

#include <vector>

// From now on the card refuses every new picture: it has no room for one, or it is gone. The function lies in a table that all devices share.
class Refusing {
public:
    Refusing(ID3D11Device* device, bool gone) {
        put(device, 5, static_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**)>(
                           [](auto*, auto*, auto*, auto**) { return E_OUTOFMEMORY; }));
        if (gone) put(device, 39, static_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*)>([](auto*) { return DXGI_ERROR_DEVICE_REMOVED; }));
    }
    ~Refusing() {
        for (const auto& [entry, before] : changed_) set(entry, before);
    }
    Refusing(const Refusing&) = delete;
    Refusing& operator=(const Refusing&) = delete;

private:
    template <class Function> void put(ID3D11Device* device, std::size_t place, Function function) {
        auto& entry = (*reinterpret_cast<void***>(device))[place];
        changed_.push_back({entry, entry});
        set(entry, reinterpret_cast<void*>(function));
    }
    static void set(void*& entry, void* function) {
        DWORD before = 0;
        CHECK(VirtualProtect(&entry, sizeof entry, PAGE_READWRITE, &before));
        entry = function;
        VirtualProtect(&entry, sizeof entry, before, &before);
    }
    struct Changed {
        void*& entry;
        void* before;
    };
    std::vector<Changed> changed_;
};
