// Shows the fields of a Source in a window, 59.94 a second. What it calls and in which order is what the game's runtime does.
#pragma once

#include "source.h"

#include "d3d11.h"
#include "pacer.h"
#include "presenter.h"
#include "window.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class Player {
public:
    using MakeDevice = std::function<Microsoft::WRL::ComPtr<ID3D11Device>()>; // again after each loss of the device
    Player(Source& source, MakeDevice make, const renderer::Window::Options& options);
    ~Player();

    bool turn(); // messages, then the fields that are due; false when the user has closed the window
    void run() { while (turn()) {} }

    // For tests: every finished picture, before it is presented.
    std::function<void(const renderer::Presenter::Surface&)> finished;

    [[nodiscard]] renderer::Window& window() { return window_; }
    [[nodiscard]] renderer::Memory& memory() { return memory_; }
    [[nodiscard]] unsigned factor() const { return factor_; }
    [[nodiscard]] bool paused() const { return paused_; }
    [[nodiscard]] std::uint64_t fields() const { return fields_; } // since the program began
    [[nodiscard]] std::uint64_t pictures() const { return pictures_; } // presented

private:
    class CardClock;
    void guarded(const std::function<void()>& work); // makes a lost device new
    void make_device();
    void make_backend();
    void key(unsigned key, bool repeated);
    void play(unsigned fields);
    void step(bool back);
    void go_to(std::size_t position);
    void repeat();
    void start(); // the source from its beginning
    void show(bool at_once);
    void tell(); // the title

    Source& source_;
    MakeDevice make_;
    renderer::Memory memory_;
    renderer::PaletteMemory palettes_{};             // from one backend to the next
    renderer::Window window_;
    std::unique_ptr<renderer::Presenter> presenter_; // before the window goes
    std::unique_ptr<renderer::Direct3D11> direct_;   // before its device goes
    std::unique_ptr<CardClock> clock_;
    renderer::Pacer pacer_;
    std::optional<renderer::Display> display_;
    std::string card_;
    std::wstring name_, title_;
    unsigned factor_ = 3;
    bool paused_ = false, busy_ = false, redraw_ = true, shown_ = false, ended_ = false, repeat_ = false;
    std::uint64_t fields_ = 0, pictures_ = 0;
    double processor_ = 0, told_ = 0; // milliseconds, seconds
};
