#pragma once

#include "screen.h"
#include "card_load.h"
#include "clock.h"
#include "drawing_thread.h"
#include "graphics.h"
#include "menu_session.h"
#include "card.h"
#include "window_thread.h"
#include "window/pacer.h"
#include "window/presenter.h"
#include "extra_pictures.h"
#include "distance.h"

#include <atomic>
#include <mutex>

namespace ae3 {

struct Screen::Parts { // they go in the opposite order
    static constexpr const wchar_t *title = L"Ape Escape 3";
    explicit Parts(const Options &o);
    ~Parts();
    static void keep(ID3D11Device *device, ID3D11Texture2D *texture, const std::filesystem::path &file, bool smaller);
    const Options options;
    std::shared_ptr<WindowThread> owner;
    WindowThread &window;
    Card card{*this, options};
    const double field = PictureClock::seconds_of_a_field();
    struct Both {
        explicit Both(double seconds) : refresh(seconds) {}
        std::atomic<bool> paints{true}; // a card on which this fails has no menu, but it has the game
        std::atomic<bool> refuses_slanted{false}; // it cannot draw everything twice, and the player has not been told
        std::atomic<bool> new_device{false}, looks_for_card{false}, waits_for_player{false}, loses{false}, full{false}; // the last two: for tests
        std::atomic<std::uint64_t> read_backs{0}; // how often the processor has waited for the card

        std::atomic<bool> start_again = false;
        std::atomic<bool> closing = false;
        renderer::Reserve reserve;
        std::atomic<double> refresh; // seconds
        std::atomic<std::uint64_t> done_count{0}; // so many of them are on their way to the screen, or left out
        std::atomic<std::uint64_t> menu_picture{0}; // menu request in progress, including the wait for the previous picture
        std::mutex lock; // for `presenter`
    } both{field};
    std::uint64_t last_menu_picture = 0; // only the watchdog

    struct Game {
        explicit Game(Parts &parts);
        // The waiting thread holds a reference for one refresh. The card may be replaced after that.
        std::shared_ptr<renderer::Presenter> presenter_now() const;
        Parts &p;
        bool asked_farther = p.options.see_farther;
        bool show_speed;
        std::function<double()> way_to_player;
        renderer::Pacer pacer;
        Menu menu;
        MenuFile file;
        bool by_player = false; // something in it. Then a player has to hear if it cannot be written
        bool told_unsaved = false; // and he has heard it
        unsigned pace = 100;
        double next_show = 0;
        unsigned due = 1; // fields that the game may still run before it has to ask for a refresh
        double due_since = 0; // the refresh for which they are due
        double began = 0; // when the game has begun with this field
        double told = 0;
        std::uint64_t told_field = 0;
        unsigned marks = 0;
        renderer::Form form = renderer::Form::normal; // as the game is set
        Graphics::Ticket field_end = 0; // the last list or picture that the field before has posted
        struct Asked { // a picture: its place among the lists, and its number for the drawing thread, which is known when the lists before it are done
            renderer::DrawingCost cost;
            unsigned mark = 0;
            std::uint64_t field = 0;
            Graphics::Ticket ticket = 0;
            std::size_t work = 0;
        };
        std::array<Asked, 4> asked; // the last ones
        std::uint64_t asked_count = 0, collected = 0;
    } game{*this};

    // Only work submitted to this thread touches card after startup.
    DrawingThread drawing;
    ExtraPictures extra{*this};
    Distance distance;
};

} // namespace ae3
