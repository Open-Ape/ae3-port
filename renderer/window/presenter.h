// The device, the swap chain of a window, and the clock of the screen it is on.
#pragma once

#include "pacer.h"
#include "window.h"

#include "d3d11.h"

#include <d3d11_1.h> // brings the d3d11.h of Windows; by its own name the one of this library would be found
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <atomic>
#include <span>
#include <string>
#include <vector>

namespace renderer {

// The card that Windows calls the fastest, on old versions of it the one with the most memory; without a card, WARP.
// `card_only`: throws instead. After a loss, because while a driver is replaced there is no card for some seconds: try again.
// `wanted`: a part of a card's name. If no card has it, it is the fastest again. "processor" is WARP.
[[nodiscard]] Microsoft::WRL::ComPtr<ID3D11Device> make_best_device(bool card_only = false, const std::string& wanted = {});
[[nodiscard]] std::vector<std::string> names_of_cards(); // the fastest first; without WARP
[[nodiscard]] bool is_card(const std::string& name, const std::string& wanted); // has the name `wanted` in it? Large and small letters are the same
// Which of the names has `wanted` in it; 0, the fastest, if none has.
[[nodiscard]] std::size_t choose_card(std::span<const std::string> names, const std::string& wanted);
[[nodiscard]] std::string name_of(ID3D11Device* device);
// Which card it is, as a number that stays the same until the card or its driver goes; 0 for WARP. And the one that
// make_best_device() would take now, 0 if there is none.
[[nodiscard]] std::uint64_t card_of(ID3D11Device* device);
[[nodiscard]] std::uint64_t best_card(const std::string& wanted = {});
// Has no memory of its own: a part of the processor, and WARP. Such a card draws several times slower than others.
[[nodiscard]] bool is_integrated(ID3D11Device* device);
inline constexpr const char* processor = "processor"; // the name of WARP for the player

// The form of a television's picture. The game draws as many points for a wide one, and the television makes each of them wider.
enum class Form { normal, wide }; // 4:3, 16:9
// The largest rectangle of that form in the middle of a surface.
[[nodiscard]] Rectangle television(std::uint32_t width, std::uint32_t height, Form form = Form::normal);

// The number of buffers is capacity. Growing the queue
// releases another place on the signal. Shrinking it does not take it back. While the screen is switched off nothing gives a signal: then
// one more is `owed`.
template <class Chain>
HRESULT change_latency(Chain& chain, unsigned from, unsigned to, HANDLE signal, unsigned& owed) {
    const auto set = chain.SetMaximumFrameLatency(to);
    if (set == E_NOTIMPL) return S_FALSE; // Wine without DXVK waits in Present(), as at construction
    if (SUCCEEDED(set) && to < from && WaitForSingleObject(signal, 100) != WAIT_OBJECT_0) ++owed;
    return set;
}

// Throws DeviceLost when the device is gone. Then drop this and everything else of the device, and make them new for the same
// window. The window must live longer, and can have only one of these at a time.
class Presenter {
public:
    Presenter(Window& window, Microsoft::WRL::ComPtr<ID3D11Device> device);
    ~Presenter();
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;

    struct Surface {
        ID3D11Texture2D* texture;
        ID3D11RenderTargetView* view; // R8G8B8A8, black everywhere
        Rectangle picture;            // where the game's picture belongs
    };
    // Two places in the queue for consecutive refreshes on fast screens. At
    // normal speed there is only ever one. Takes effect at the next begin().
    void queue_extras(bool two) { wanted_ = two ? 2u : 1u; }
    [[nodiscard]] bool two_places() const { return latency_ == 2; }
    // The surface for the next picture, as large as the window is now.
    // Waits for room in the queue. Not for a minimized window.
    [[nodiscard]] Surface begin(Form form = Form::normal);
    // For an optional picture. Keep a signal for begin() even if the deadline passes.
    // `had_to_wait`: the picture before had not been taken by the screen yet.
    bool room_for_extra(double earliest, double deadline, bool* had_to_wait = nullptr);
    [[nodiscard]] double waited() const { return waited_; } // so many seconds, the last time
    // `at_once`: do not wait for the last picture's turn. For drawing while the user changes the size.
    void present(bool at_once = false);

    // Sleeps until the screen with the window begins its next refresh, and returns the time in seconds. If one has begun since the last call,
    // it returns at once, with the time of that one. Where there is no such
    // screen, or it is switched off, a timer takes its place. Finds a lost device also while nothing is presented.
    // `flushes`: hands the card its work while the window is minimized. false, if another thread draws: the rest of this may be called beside it.
    double wait_for_refresh(bool flushes = true);
    [[nodiscard]] double refresh(); // seconds between two of them, as Windows says
    void screens_changed() { screen_ = nullptr; }
    [[nodiscard]] static double now();
    void check_device() const; // throws DeviceLost if it is gone: for a pause, in which nothing else would notice

    [[nodiscard]] ID3D11Device* device() const { return device_.Get(); }

private:
    void find_screen();
    void check(HRESULT result, const char* what) const;

    Window& window_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain2> chain_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> view_;
    HANDLE room_ = nullptr, timer_ = nullptr, extra_timer_ = nullptr;
    bool has_room_ = false;
    bool third_buffer_ = false;
    unsigned wanted_ = 1, latency_ = 1;
    double waited_ = 0;
    unsigned owed_ = 0; // waits that ended without a signal: it comes later
    std::atomic<double> taken_ = 0; // when the screen has taken a picture for which the next one had to wait, for the thread in wait_for_refresh
    std::uint32_t width_ = 0, height_ = 0;

    HMONITOR screen_ = nullptr;
    std::atomic<DWORD> screen_thread_ = 0; // checked in strict mode
    Microsoft::WRL::ComPtr<IDXGIOutput> output_;
    double refresh_ = 1.0 / 60;
    Refreshes refreshes_;
};

} // namespace renderer
