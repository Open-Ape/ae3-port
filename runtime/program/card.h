#pragma once

#include "screen.h"
#include "card_load.h"
#include "clock.h"
#include "window/presenter.h"

namespace ae3 {

// Created and released on the drawing thread, including after a driver restart.
struct Screen::Card {
    static constexpr unsigned finest_ground = 16; // texels for a pixel, the most that the renderer can. With only two of them everything is drawn twice as well
    explicit Card(Parts &parts, const Options &o) : p(parts), requested(o.scale), slanted(o.slanted), farther(o.see_farther), look(o.look) {}
    void make_device(bool again);
    void leave_card();
    void fit_scale();
    void check();
    void begin_again();
    void recover(const std::exception &problem);

    Parts &p;
    unsigned requested;
    bool slanted, farther;
    renderer::Look look;
    bool can_show_capture() const { return look.usual() && !slanted && !farther; }
    renderer::Memory memory;
    renderer::PaletteMemory palettes{}; // from one backend to the next, and so is this:
    std::vector<std::uint8_t> download; // a picture that a list has asked for and not fetched yet
    // This side of the presenter can submit pictures, but cannot change the monitor
    // or drop the output in which the game thread waits for a refresh.
    class Output final : public renderer::Presenter {
    public:
        using renderer::Presenter::Presenter;
    private:
        using renderer::Presenter::refresh;
        using renderer::Presenter::screens_changed;
        using renderer::Presenter::wait_for_refresh;
    };
    std::shared_ptr<Output> presenter;
    std::unique_ptr<renderer::Direct3D11> backend;
    std::optional<renderer::OverlayPainter> ink;
    void paint(const renderer::Overlay &overlay, ID3D11RenderTargetView *to);
    CardLoad load;
    Fineness fineness{PictureClock::seconds_of_a_field()}; // for a scale that nobody has set
    double card_time = 0, card_longest = 0; // seconds that the card has worked
    double card_now = 1;                    // for one of the last fields; long, as long as it has not said anything
    std::uint64_t card_fields = 0;          // for so many fields
    std::string name;
    bool shown = false;
    unsigned scale = 0, wanted = 0; // wanted: what the window needs
    unsigned most_scale = renderer::Direct3D11::highest_scale; // less when the card has had no room for more
    std::uint64_t card_number = 0; // renderer::card_of(): 0 if the processor draws
    bool had_card = false;         // at the start: one that can be used here
    bool looks_for_better = false; // after a loss, until the best card draws again
    unsigned returns = 0;          // to a better one
    double looked = 0, trouble = 0; // when: for a better card, and when Direct3D has refused something
    unsigned troubles = 0;          // in the last seconds
    renderer::Form drawn_form = renderer::Form::normal; // of the picture that is drawn
};

} // namespace ae3
