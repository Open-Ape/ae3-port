#include "../drawing_cost.h"
#include "presenter.h"
#include "oddities.h"

#include <dxgi1_6.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <utility>
#include <stdexcept>

namespace renderer {

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT chain_flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

// A window can have no inside at all, or over several screens be larger than a surface may be.
UINT pixels(std::uint32_t of_window) { return std::clamp<UINT>(of_window, 1, D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION); }

[[noreturn]] void fail(HRESULT result, const char* what, bool lost) {
    char text[96];
    std::snprintf(text, sizeof text, "window: %s failed: 0x%08lx", what, static_cast<unsigned long>(result));
    if (lost) throw DeviceLost(text);
    if (result == E_OUTOFMEMORY) throw NoRoom(text);
    throw std::runtime_error(text);
}

std::string text_of(const wchar_t* name) {
    std::string text;
    for (; *name; ++name) text += *name < 128 ? static_cast<char>(*name) : '?';
    return text;
}

struct Card {
    ComPtr<IDXGIAdapter1> adapter;
    std::string name;
    SIZE_T memory;
};

// The fastest first
std::vector<Card> cards() {
    ComPtr<IDXGIFactory1> factory;
    if (const auto r = CreateDXGIFactory1(IID_PPV_ARGS(&factory)); FAILED(r)) fail(r, "CreateDXGIFactory1", false);
    ComPtr<IDXGIFactory6> sorted;
    (void)factory.As(&sorted); // from Windows 10 1803 on
    ComPtr<IDXGIAdapter1> adapter;
    std::vector<Card> all;
    for (UINT i = 0;; ++i) {
        const auto found = sorted ? sorted->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter))
                                  : factory->EnumAdapters1(i, &adapter);
        if (FAILED(found)) break;
        DXGI_ADAPTER_DESC1 about{};
        if (FAILED(adapter->GetDesc1(&about)) || about.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        all.push_back({adapter, text_of(about.Description), about.DedicatedVideoMemory});
    }
    if (!sorted) std::ranges::stable_sort(all, std::greater{}, &Card::memory);
    return all;
}

std::string small_letters(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

} // namespace

std::vector<std::string> names_of_cards() {
    std::vector<std::string> names;
    for (const auto& card : cards()) names.push_back(card.name);
    return names;
}

bool is_card(const std::string& name, const std::string& wanted) { return small_letters(name).find(small_letters(wanted)) != std::string::npos; }

std::size_t choose_card(std::span<const std::string> names, const std::string& wanted) {
    const auto found = std::ranges::find_if(names, [&](const std::string& name) { return is_card(name, wanted); });
    return found == names.end() ? 0 : static_cast<std::size_t>(found - names.begin());
}

static ComPtr<IDXGIAdapter1> adapter_for(const std::string& wanted) {
    const auto all = cards();
    std::vector<std::string> names;
    for (const auto& card : all) names.push_back(card.name);
    return all.empty() ? nullptr : all[choose_card(names, wanted)].adapter;
}

ComPtr<ID3D11Device> make_best_device(bool card_only, const std::string& wanted) {
    const bool without_card = small_letters(wanted) == processor;
    const auto adapter = without_card ? nullptr : adapter_for(wanted);
    if (!adapter && card_only && !without_card) fail(DXGI_ERROR_NOT_FOUND, "looking for a graphics card", false);
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ComPtr<ID3D11Device> device;
    const auto make = [&](IDXGIAdapter* card, UINT flags) {
        return D3D11CreateDevice(card, card ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr, flags, &level, 1, D3D11_SDK_VERSION, &device, nullptr, nullptr);
    };
    constexpr UINT for_the_menu = D3D11_CREATE_DEVICE_BGRA_SUPPORT; // Direct2D draws it on the final surface
    auto made = make(adapter.Get(), for_the_menu);
    if (FAILED(made) && adapter) made = make(adapter.Get(), 0); // better a card without the menu than the processor with it
    if (FAILED(made) && adapter && !card_only) made = make(nullptr, for_the_menu); // too old
    if (FAILED(made)) fail(made, "D3D11CreateDevice", false);
    return device;
}

std::string name_of(ID3D11Device* device) {
    ComPtr<IDXGIDevice> card;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC about{};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&card))) || FAILED(card->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&about))) return "?";
    return text_of(about.Description);
}

static std::uint64_t number_of(IDXGIAdapter1* adapter) {
    DXGI_ADAPTER_DESC1 about{};
    if (!adapter || FAILED(adapter->GetDesc1(&about)) || about.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) return 0;
    return std::uint64_t{static_cast<std::uint32_t>(about.AdapterLuid.HighPart)} << 32 | about.AdapterLuid.LowPart;
}

std::uint64_t card_of(ID3D11Device* device) {
    ComPtr<IDXGIDevice> card;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter1> described;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&card))) || FAILED(card->GetAdapter(&adapter)) || FAILED(adapter.As(&described))) return 0;
    return number_of(described.Get());
}

bool is_integrated(ID3D11Device* device) {
    D3D11_FEATURE_DATA_D3D11_OPTIONS2 about{};
    return SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &about, sizeof about)) && about.UnifiedMemoryArchitecture;
}

std::uint64_t best_card(const std::string& wanted) {
    try {
        return small_letters(wanted) == processor ? 0 : number_of(adapter_for(wanted).Get());
    } catch (const std::runtime_error&) { // no list of cards, as while a driver is replaced
        return 0;
    }
}

Rectangle television(std::uint32_t width, std::uint32_t height, Form form) {
    const std::uint32_t w = form == Form::wide ? 16 : 4, h = form == Form::wide ? 9 : 3;
    const auto across = std::min(width, (height * w + h / 2) / h), down = std::min(height, (width * h + w / 2) / w);
    return {(width - across) / 2, (height - down) / 2, across, down};
}

void Presenter::check(HRESULT result, const char* what) const {
    if (FAILED(result)) fail(result, what, device_->GetDeviceRemovedReason() != S_OK);
}

Presenter::Presenter(Window& window, ComPtr<ID3D11Device> device) : window_(window), device_(std::move(device)) {
    device_->GetImmediateContext(&context_);
    ComPtr<IDXGIDevice> card;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    check(device_.As(&card), "IDXGIDevice");
    check(card->GetAdapter(&adapter), "GetAdapter");
    check(adapter->GetParent(IID_PPV_ARGS(&factory)), "IDXGIFactory2");

    width_ = pixels(window.width()), height_ = pixels(window.height());
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width_, desc.Height = height_;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_NONE; // while the size changes, the old picture stays as it is instead of being stretched
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = chain_flags;
    ComPtr<IDXGISwapChain1> chain;
    check(factory->CreateSwapChainForHwnd(device_.Get(), window.handle(), &desc, nullptr, nullptr, &chain), "CreateSwapChainForHwnd");
    check(chain.As(&chain_), "IDXGISwapChain2");
    // Alt+Enter is the window's own, and it changes no resolution.
    check(factory->MakeWindowAssociation(window.handle(), DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");
    if (const auto set = chain_->SetMaximumFrameLatency(1); set != E_NOTIMPL) {
        check(set, "SetMaximumFrameLatency");
        room_ = chain_->GetFrameLatencyWaitableObject();
    } else { // Wine's own Direct3D had no such signal in 10.0 and 11.0. There the waiting is left to Present()
        room_ = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    }
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer_) timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS); // before Windows 10 1803
}

Presenter::~Presenter() {
    view_.Reset(), texture_.Reset(), chain_.Reset();
    // The device destroys late, and a window can have only one swap chain at a time.
    context_->ClearState();
    context_->Flush();
    if (room_) CloseHandle(room_);
    if (timer_) CloseHandle(timer_);
    if (extra_timer_) CloseHandle(extra_timer_);
}

bool Presenter::room_for_extra(double earliest, double deadline, bool* had_to_wait) {
    DrawingStep timing(DrawingCost::wait);
    if (owed_ || now() >= deadline) return false;
    if (!has_room_) {
        context_->Flush();
        const bool waits = WaitForSingleObject(room_, 0) != WAIT_OBJECT_0;
        if (had_to_wait) *had_to_wait = waits;
        const auto left = static_cast<DWORD>(std::clamp((deadline - now()) * 1000, 0.0, 20.0));
        if (waits) {
            const double from = now();
            const bool missed = WaitForSingleObject(room_, left) != WAIT_OBJECT_0;
            DrawingStep::queue(now() - from, missed, true);
            if (missed) return false;
        }
        has_room_ = true;
    }
    // The game thread owns timer_ and WaitForVBlank. A low limit on a faster
    // panel can leave a full refresh between the two presents.
    if (const double left = earliest - now(); left > 0.0005) {
        if (!extra_timer_) extra_timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        LARGE_INTEGER time;
        time.QuadPart = -static_cast<LONGLONG>(left * 1e7);
        if (!extra_timer_ || !SetWaitableTimer(extra_timer_, &time, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(extra_timer_, static_cast<DWORD>(std::clamp((deadline - now()) * 1000, 0.0, 20.0))) != WAIT_OBJECT_0)
            return false;
    }
    return now() < deadline && !window_.minimized();
}

Presenter::Surface Presenter::begin(Form form) {
    DrawingStep timing(DrawingCost::wait);
    // Every present needs one wait. The limit is for screens that are switched off or being changed.
    bool paid = false;
    while (owed_ && WaitForSingleObject(room_, 0) == WAIT_OBJECT_0) --owed_, paid = true;
    // If nothing follows a late signal, it was the one for this present and the late one is lost. Still waiting for it would
    // cost the full time at every picture from now on.
    waited_ = 0;
    if (!has_room_ && WaitForSingleObject(room_, 0) != WAIT_OBJECT_0) {
        context_->Flush(); // the card can draw the next picture while this thread waits. Else the driver may keep it until present()
        const double from = now();
        const bool lost = WaitForSingleObject(room_, 100) == WAIT_TIMEOUT;
        const double time = now();
        DrawingStep::queue(time - from, lost, false);
        if (lost) owed_ = paid ? 0 : owed_ + 1;
        else taken_ = time, waited_ = time - from;
    }
    has_room_ = true;
    const auto width = pixels(window_.width()), height = pixels(window_.height());
    // A temporary drop to one extra picture changes how many frames
    // may be queued, not their size. Keep the third buffer once a fast
    // screen has needed it. ResizeBuffers discards all outstanding views.
    const bool grow = wanted_ == 2 && !third_buffer_;
    if (width != width_ || height != height_ || grow) {
        DrawingStep resize(DrawingCost::resize);
        view_.Reset(), texture_.Reset();
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        check(chain_->ResizeBuffers(grow ? 3 : 0, width, height, DXGI_FORMAT_UNKNOWN, chain_flags), "ResizeBuffers");
        if (grow) third_buffer_ = true;
        width_ = width, height_ = height;
    }
    if (wanted_ != latency_) {
        DrawingStep depth(DrawingCost::latency);
        check(change_latency(*chain_.Get(), latency_, wanted_, room_, owed_), "SetMaximumFrameLatency");
        latency_ = wanted_;
    }
    if (!view_) {
        check(chain_->GetBuffer(0, IID_PPV_ARGS(&texture_)), "GetBuffer");
        check(device_->CreateRenderTargetView(texture_.Get(), nullptr, &view_), "CreateRenderTargetView");
    }
    const float black[4]{0, 0, 0, 1};
    context_->ClearRenderTargetView(view_.Get(), black);
    return {texture_.Get(), view_.Get(), television(width, height, form)};
}

void Presenter::present(bool at_once) {
    DrawingStep timing(DrawingCost::present);
    has_room_ = false;
    const auto status = chain_->Present(at_once ? 0 : 1, 0);
    if (status == DXGI_STATUS_OCCLUDED) DrawingStep::occluded();
    check(status, "Present");
}

double Presenter::now() {
    LARGE_INTEGER count, second;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&second);
    return static_cast<double>(count.QuadPart) / static_cast<double>(second.QuadPart);
}

void Presenter::find_screen() {
    if (ae3::oddities.strict()) {
        DWORD first = 0;
        const auto here = GetCurrentThreadId();
        if (!screen_thread_.compare_exchange_strong(first, here) && first != here)
            throw std::logic_error("Only the thread waiting for refreshes may change the monitor");
    }
    const auto screen = MonitorFromWindow(window_.handle(), MONITOR_DEFAULTTONEAREST);
    if (screen == screen_) return;
    screen_ = screen, output_.Reset(), refresh_ = 1.0 / 60;
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    // 0 and 1 mean that the driver does not say.
    if (GetMonitorInfoW(screen, &info) && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
        refresh_ = 1.0 / mode.dmDisplayFrequency;
    // It can belong to another card than the one that draws. A new factory, because an old one does not see changes.
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        ComPtr<IDXGIOutput> output;
        for (UINT k = 0; adapter->EnumOutputs(k, &output) == S_OK; ++k) {
            DXGI_OUTPUT_DESC about{};
            if (SUCCEEDED(output->GetDesc(&about)) && about.Monitor == screen) {
                output_ = output;
                return;
            }
        }
    }
}

double Presenter::refresh() {
    find_screen();
    return refresh_;
}

void Presenter::check_device() const { check(device_->GetDeviceRemovedReason(), "the device"); }

double Presenter::wait_for_refresh(bool flushes) {
    check_device();
    if (flushes && window_.minimized()) context_->Flush(); // no present does it, and the work for the card would pile up in main memory
    find_screen();
    if (const double passed = refreshes_.passed(now(), refresh_, taken_.exchange(0))) return passed;
    const bool waited = output_ && SUCCEEDED(output_->WaitForVBlank());
    if (const double left = refreshes_.missing(now(), waited, refresh_)) {
        LARGE_INTEGER time;
        time.QuadPart = -static_cast<LONGLONG>(left * 1e7);
        if (timer_ && SetWaitableTimer(timer_, &time, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 100);
        else Sleep(1);
    }
    const double time = now();
    refreshes_.begin(time, refresh_);
    return time;
}

} // namespace renderer
