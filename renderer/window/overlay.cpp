#include "overlay.h"

#include <d3d11_1.h>
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

namespace renderer {
namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("The menu could not be drawn (" + std::to_string(result) + ").");
}

D2D1_COLOR_F colour(std::uint32_t rgba) {
    return D2D1::ColorF(rgba >> 8, static_cast<float>(rgba & 255) / 255);
}

std::wstring wide(const std::string& words) {
    const auto length = static_cast<int>(std::min<std::size_t>(words.size(), 1024));
    std::wstring result(length, L'\0');
    result.resize(MultiByteToWideChar(CP_UTF8, 0, words.data(), length, result.data(), length));
    return result;
}

} // namespace

struct OverlayPainter::Ink {
    ComPtr<ID2D1DeviceContext> canvas;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteFactory> writing;
    ComPtr<IDWriteInMemoryFontFileLoader> loader;
    ComPtr<IDWriteFontCollection1> letters;

    // Windows 10 before 1703 has no in-memory font loader. The system face is the fallback there.
    void font() {
        const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(201), RT_RCDATA);
        ComPtr<IDWriteFactory5> factory;
        if (!resource || FAILED(writing.As(&factory))) return;
        const auto memory = LockResource(LoadResource(nullptr, resource));
        if (!memory) return;
        check(factory->CreateInMemoryFontFileLoader(&loader));
        check(factory->RegisterFontFileLoader(loader.Get()));
        ComPtr<IDWriteFontFile> file;
        check(loader->CreateInMemoryFontFileReference(factory.Get(), memory, SizeofResource(nullptr, resource), nullptr, &file));
        ComPtr<IDWriteFontSetBuilder1> builder;
        ComPtr<IDWriteFontSet> set;
        check(factory->CreateFontSetBuilder(&builder));
        check(builder->AddFontFile(file.Get()));
        check(builder->CreateFontSet(&set));
        check(factory->CreateFontCollectionFromFontSet(set.Get(), &letters));
    }

    ~Ink() {
        if (loader) writing->UnregisterFontFileLoader(loader.Get());
    }

    bool text(const Overlay::Text& line) { // whether all of it is there
        const auto words = wide(line.words);
        if (words.empty()) return true;
        const float width = static_cast<float>(line.width), height = static_cast<float>(line.room);
        ComPtr<IDWriteTextFormat> format;
        check(writing->CreateTextFormat(letters ? L"Atkinson Hyperlegible" : L"Segoe UI", letters.Get(), DWRITE_FONT_WEIGHT_BOLD,
                                        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(line.height), L"", &format));
        format->SetTextAlignment(line.align == Overlay::Align::left ? DWRITE_TEXT_ALIGNMENT_LEADING :
                                 line.align == Overlay::Align::right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_CENTER);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (!line.wrap) format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComPtr<IDWriteTextLayout> layout;
        const auto count = static_cast<UINT32>(words.size());
        check(writing->CreateTextLayout(words.data(), count, format.Get(), width, height, &layout));
        // A device name can be long. Fit a short overrun and trim longer ones at a character boundary.
        float size = static_cast<float>(line.height);
        const float minimum = size * (line.wrap ? 0.60f : 0.72f);
        bool whole = true;
        DWRITE_TEXT_METRICS metrics{};
        for (;;) {
            check(layout->GetMetrics(&metrics));
            if (metrics.width <= width && metrics.height <= height) break;
            if (size <= minimum) {
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                ComPtr<IDWriteInlineObject> dots;
                check(writing->CreateEllipsisTrimmingSign(layout.Get(), &dots));
                check(layout->SetTrimming(&trim, dots.Get()));
                whole = false;
                break;
            }
            size = std::max(minimum, size * 0.94f);
            check(layout->SetFontSize(size, {0, count}));
        }
        brush->SetColor(colour(line.rgba));
        canvas->DrawTextLayout({static_cast<float>(line.x), static_cast<float>(line.y)}, layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        return whole;
    }
};

OverlayPainter::OverlayPainter(ID3D11Device* device) : ink_(std::make_unique<Ink>()) {
    ComPtr<IDXGIDevice> graphics;
    check(device->QueryInterface(IID_PPV_ARGS(&graphics)));
    ComPtr<ID2D1Device> drawing;
    check(D2D1CreateDevice(graphics.Get(), nullptr, &drawing));
    check(drawing->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &ink_->canvas));
    check(ink_->canvas->CreateSolidColorBrush(colour(0xffffffff), &ink_->brush));
    ink_->canvas->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(ink_->writing.GetAddressOf())));
    ink_->font();
}

OverlayPainter::~OverlayPainter() = default;

unsigned OverlayPainter::draw(const Overlay& overlay, ID3D11RenderTargetView* view) {
    auto& ink = *ink_;
    ComPtr<ID3D11Resource> buffer;
    ComPtr<IDXGISurface> surface;
    view->GetResource(&buffer);
    check(buffer.As(&surface));
    ComPtr<ID2D1Bitmap1> target;
    const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                   D2D1::PixelFormat(DXGI_FORMAT_R8G8B8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    check(ink.canvas->CreateBitmapFromDxgiSurface(surface.Get(), properties, &target));
    ink.canvas->SetTarget(target.Get());
    ink.canvas->BeginDraw();
    for (const auto& plate : overlay.plates) {
        const auto& a = plate.area;
        const D2D1_ROUNDED_RECT shape{{float(a.x), float(a.y), float(a.x + a.width), float(a.y + a.height)}, plate.radius, plate.radius};
        ink.brush->SetColor(colour(plate.rgba));
        if (plate.stroke > 0) ink.canvas->DrawRoundedRectangle(shape, ink.brush.Get(), plate.stroke);
        else ink.canvas->FillRoundedRectangle(shape, ink.brush.Get());
    }
    unsigned cut = 0;
    for (const auto& line : overlay.text) cut += !ink.text(line);
    const auto result = ink.canvas->EndDraw();
    ink.canvas->SetTarget(nullptr);
    if (result == D2DERR_RECREATE_TARGET) throw DeviceLost("drawing the menu");
    check(result);
    return cut;
}

} // namespace renderer
