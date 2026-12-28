// WASAPI, shared with all other programs, driven by its event. The format is the device's own; the conversion happens in
// SoundStream and encode(), so Windows adds none of its own.
#include "sound_device.h"
#include "sound_format.h"
#include "windows_things.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <functiondiscoverykeys_devpkey.h> // needs what the ones above define

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#ifdef __clang__
#pragma clang diagnostic ignored "-Wlanguage-extension-token" // __uuidof, which Windows' own macros use as well
#endif

namespace platform {
namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    char text[96];
    std::snprintf(text, sizeof text, "sound: %s failed: 0x%08lx", what, static_cast<unsigned long>(result));
    throw SoundDeviceLost(text);
}

template <class T>
struct Freed { // memory that COM hands out
    T* it = nullptr;
    Freed() = default;
    Freed(const Freed&) = delete;
    Freed& operator=(const Freed&) = delete;
    ~Freed() { CoTaskMemFree(it); }
};

std::optional<SoundFormat> understand(const WAVEFORMATEX& w) {
    SoundFormat f;
    f.rate = w.nSamplesPerSec, f.channels = w.nChannels;
    std::uint32_t mask = 0;
    bool real = w.wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (w.wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto& more = reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(w);
        mask = more.dwChannelMask;
        // The first four bytes of this name are the old number of the format.
        real = more.SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT;
        if (!real && more.SubFormat.Data1 != WAVE_FORMAT_PCM) return {};
    } else if (!real && w.wFormatTag != WAVE_FORMAT_PCM) {
        return {};
    }
    if (!f.channels || f.rate < 8000) return {};
    if (real && w.wBitsPerSample == 32) f.kind = SoundFormat::Kind::float32;
    else if (!real && w.wBitsPerSample == 16) f.kind = SoundFormat::Kind::int16;
    else if (!real && w.wBitsPerSample == 24) f.kind = SoundFormat::Kind::int24;
    else if (!real && w.wBitsPerSample == 32) f.kind = SoundFormat::Kind::int32;
    else return {};
    place_speakers(f, mask);
    return f;
}

std::string utf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(std::max(size, 1)) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

class Wasapi final : public SoundDevice {
public:
    explicit Wasapi(IMMDevice* device) {
        Freed<wchar_t> id;
        check(device->GetId(&id.it), "GetId");
        id_ = id.it;
        name_ = "sound device";
        ComPtr<IPropertyStore> about;
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &about)) && SUCCEEDED(about->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
            name_ = utf8(value.pwszVal);
        PropVariantClear(&value);

        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client_), "Activate");
        Freed<WAVEFORMATEX> format;
        check(client_->GetMixFormat(&format.it), "GetMixFormat");
        const auto known = understand(*format.it);
        if (!known) throw SoundDeviceLost("sound: a format that is not known here");
        format_ = *known;
        REFERENCE_TIME period = 0;
        check(client_->GetDevicePeriod(&period, nullptr), "GetDevicePeriod");
        check(client_->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, format.it, nullptr), "Initialize");
        check(client_->GetBufferSize(&size_), "GetBufferSize");
        check(client_->SetEventHandle(news_.get()), "SetEventHandle");
        check(client_->GetService(IID_PPV_ARGS(&render_)), "GetService");
        check(client_->GetService(IID_PPV_ARGS(&clock_)), "GetService");
        check(clock_->GetFrequency(&clock_rate_), "GetFrequency");
        LARGE_INTEGER ticks{};
        QueryPerformanceFrequency(&ticks);
        ticks_ = static_cast<double>(ticks.QuadPart);
        // Windows takes one period at a time and then sends its event. More than one in the buffer would only be delay, for good: a PC that needs a second one
        // shows it by a gap, and gets it then, in look_at_clock().
        period_ = std::min(size_, static_cast<UINT32>(std::ceil(static_cast<double>(period) * 1e-7 * format_.rate)));
        depth_ = period_;
        silence(depth_);
        check(client_->Start(), "Start");
    }
    ~Wasapi() override { client_->Stop(); }

    [[nodiscard]] const std::wstring& id() const { return id_; }
    [[nodiscard]] const std::string& name() const override { return name_; }
    [[nodiscard]] double rate() const override { return format_.rate; }
    [[nodiscard]] double period() const override { return period_ / format_.rate; }
    [[nodiscard]] void* news() const override { return news_.get(); }
    [[nodiscard]] unsigned gaps() const override { return gaps_; }
    [[nodiscard]] std::size_t held() override {
        UINT32 waiting = 0;
        check(client_->GetCurrentPadding(&waiting), "GetCurrentPadding");
        return waiting;
    }
    [[nodiscard]] std::size_t room() override {
        look_at_clock();
        const auto waiting = held();
        return depth_ > waiting ? depth_ - waiting : 0;
    }
    void write(std::span<const float> pairs) override {
        const auto count = static_cast<UINT32>(pairs.size() / 2);
        BYTE* to = nullptr;
        check(render_->GetBuffer(count, &to), "GetBuffer");
        encode(pairs, format_, to);
        check(render_->ReleaseBuffer(count, 0), "ReleaseBuffer");
        written_ += count;
    }
    [[nodiscard]] double delay() override { return delay_; }

private:
    void silence(UINT32 count) {
        BYTE* to = nullptr;
        check(render_->GetBuffer(count, &to), "GetBuffer");
        check(render_->ReleaseBuffer(count, AUDCLNT_BUFFERFLAGS_SILENT), "ReleaseBuffer");
        written_ += count;
    }

    // The device's own clock says what can be heard now. So the way through Windows and the driver, which no other call tells,
    // is part of the delay. If it stands still for a moment, there was nothing to play.
    void look_at_clock() {
        UINT64 place = 0, then = 0;
        if (clock_->GetPosition(&place, &then) != S_OK || !place) return; // S_FALSE: it had no time to answer
        LARGE_INTEGER ticks{};
        QueryPerformanceCounter(&ticks);
        const double now = static_cast<double>(ticks.QuadPart) / ticks_, at = static_cast<double>(then) * 1e-7;
        const double heard = static_cast<double>(place) / static_cast<double>(clock_rate_);
        delay_ = std::max(0.0, static_cast<double>(written_) / format_.rate - (heard + now - at));
        const double behind = at - heard; // grows only by the difference of two clocks, or when it stands
        if (looks_ < 50) behind_ = behind, ++looks_; // half a second to settle
        else if (behind - behind_ > 0.003) {
            // What lies between here and the ear still plays for a moment, so one gap shows itself bit by bit: settle again.
            ++gaps_, behind_ = behind, looks_ = 0;
            // This PC does not wake us in time. Then one period more is the lesser evil, once.
            depth_ = std::min(size_, 2 * period_);
        } else behind_ += (behind - behind_) * 0.05;
    }

    std::wstring id_;
    std::string name_;
    SoundFormat format_;
    Handle news_ = make_event(false);
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> render_;
    ComPtr<IAudioClock> clock_;
    UINT32 size_ = 0, period_ = 0, depth_ = 0;
    UINT64 clock_rate_ = 1, written_ = 0;
    double ticks_ = 1, delay_ = 0, behind_ = 0;
    unsigned looks_ = 0, gaps_ = 0;
};

// Windows calls this on threads of its own.
class News final : public IMMNotificationClient {
public:
    explicit News(std::function<void()> changed) : changed_(std::move(changed)) {}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) changed_();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return changed_(), S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    // It belongs to WindowsSound, which takes it back before it ends.
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID what, void** to) override {
        const bool known = what == __uuidof(IUnknown) || what == __uuidof(IMMNotificationClient);
        *to = known ? static_cast<IMMNotificationClient*>(this) : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }

private:
    std::function<void()> changed_;
};

class WindowsSound final : public SoundSystem {
public:
    explicit WindowsSound(std::function<void()> changed) : news_(std::move(changed)) {
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices_))))
            devices_->RegisterEndpointNotificationCallback(&news_);
    }
    ~WindowsSound() override {
        if (devices_) devices_->UnregisterEndpointNotificationCallback(&news_);
    }

    [[nodiscard]] std::unique_ptr<SoundDevice> open() override {
        const auto device = now();
        if (!device) return nullptr;
        try {
            return std::make_unique<Wasapi>(device.Get());
        } catch (const SoundDeviceLost&) {
            return nullptr;
        }
    }
    [[nodiscard]] bool chosen(const SoundDevice& device) override {
        const auto other = now();
        Freed<wchar_t> id;
        return other && SUCCEEDED(other->GetId(&id.it)) && static_cast<const Wasapi&>(device).id() == id.it;
    }

private:
    struct Com { // before everything that needs it, and gone after it
        HRESULT begun = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Com() {
            if (SUCCEEDED(begun)) CoUninitialize();
        }
    };
    [[nodiscard]] ComPtr<IMMDevice> now() const {
        ComPtr<IMMDevice> device;
        if (devices_) (void)devices_->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        return device;
    }

    Com com_;
    News news_;
    ComPtr<IMMDeviceEnumerator> devices_;
};

} // namespace

std::unique_ptr<SoundSystem> make_windows_sound(std::function<void()> changed) { return std::make_unique<WindowsSound>(std::move(changed)); }

} // namespace platform
