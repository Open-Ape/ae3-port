// The controllers of the player, as the two pads of a PlayStation 2.
#pragma once

#include "keyboard.h"
#include "ports.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace platform {

class Controller;

class Pads {
public:
    struct Options {
        KeyMap keys;
        bool in_background = false; // controllers also work while another program has the focus; the keyboard never does

        // For tests. Empty: Windows is asked.
        std::function<bool()> focused; // called from several threads
        KeyDown key_down;
        bool search = true; // for real controllers
    };
    explicit Pads(Options options);
    ~Pads();
    Pads(const Pads&) = delete;
    Pads& operator=(const Pads&) = delete;

    // For the game. Both return at once, whatever is plugged in or out. Port 0 is player 1, who is always connected because of
    // the keyboard. Without the focus everything is at rest.
    [[nodiscard]] ae3::Pad read(unsigned port);
    // The motors run on while the same order is repeated with each picture, and stop one second after the last.
    void rumble(unsigned port, bool small, std::uint8_t large);

    // For the player: "DualSense, port 1", "DualShock 4, press a button", and always "keyboard, port 1".
    [[nodiscard]] std::vector<std::string> names() const;

    void add(std::shared_ptr<Controller> controller); // the search does this; a test can bring its own

private:
    class Search;
    void sweep();

    Options options_;
    mutable std::mutex lock_; // only for the list; no device is asked while it is held
    std::vector<std::shared_ptr<Controller>> controllers_;
    Ports ports_;
    Keyboard keyboard_; // only for the game's thread
    std::unique_ptr<Search> search_; // the last one: its threads call add()
};

} // namespace platform
