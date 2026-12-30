// The controllers of the player, as the two pads of a PlayStation 2.
#pragma once

#include "layout.h"
#include "ports.h"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace platform {

// The last report, before the player's layout and stick response.
struct Device {
    std::string id, name, model, connection;
    unsigned player = 0;
    std::string same_as; // two connections can lead to one controller: then the one that is not used comes last and names the ID that both have
    Physical now;
    bool steam = false, silent = false;
    FaceHistory faces{};

    // The driver shapes these before rounding its input to the bytes in now.
    struct Travel {
        Stick left, right;
        bool operator==(const Travel&) const = default;
    };
    std::optional<Travel> travel{};
    bool operator==(const Device&) const = default;
};

class Pads {
public:
    struct Options {
        // For tests. Empty: Windows is asked.
        std::function<bool()> focused; // called from several threads
        KeyDown key_down;
        bool search = true; // for real controllers
        const Settings* settings = nullptr; // owned by the game, only read on its thread. Without them the usual ones count
        std::function<double()> clock = seconds;
    };
    explicit Pads(Options options);
    ~Pads();
    Pads(const Pads&) = delete;
    Pads& operator=(const Pads&) = delete;

    // Game thread. Take both ports at once for a field. The keyboard keeps port 0 connected.
    // Controllers at rest while another program has focus, unless background play is on.
    [[nodiscard]] std::array<ae3::Pad, 2> read_both();
    [[nodiscard]] ae3::Pad read(unsigned port);
    // The motors run on while the same order is repeated with each picture, and stop one second after the last.
    void rumble(unsigned port, bool small, std::uint8_t large);

    // Any thread. The launcher compares only raw reports, so it omits the driver's stick travel.
    [[nodiscard]] std::vector<std::string> names() const;
    [[nodiscard]] std::vector<Device> devices(bool with_travel = true) const;

    // Physical buttons for a Windows question, by the IDs of the controllers that have reported something. Empty while unfocused.
    struct BoxButtons {
        std::string model;
        std::uint32_t held = 0;
        bool steam = false;
        FaceHistory faces{};
    };
    using BoxInput = std::map<std::string, BoxButtons>;
    [[nodiscard]] BoxInput buttons_for_box() const;
    [[nodiscard]] double now() const { return options_.clock(); }

    void add(std::shared_ptr<Controller> controller); // the search does this; a test can bring its own

private:
    class Search;
    void sweep();

    Options options_;
    mutable std::mutex lock_; // only for the list; no device is asked while it is held
    std::vector<Source> sources_;
    Keyboard keyboard_; // only for the game's thread
    std::unique_ptr<Search> search_; // the last one: its threads call add()
};

} // namespace platform
