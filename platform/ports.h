// Which controller belongs to which player.
#pragma once

#include "pad_state.h"

#include <array>
#include <cstdint>
#include <string>

namespace platform {

// The first controller that somebody uses gets port 1, the next one port 2. It keeps its port until it is gone; then the port
// belongs to the next one that is used.
class Ports {
public:
    static constexpr unsigned count = 2;

    // `id`: another one for each time that a controller is plugged in. `serial`: of the controller itself, empty if it has none.
    void see(std::uint32_t id, const std::string& serial, const Controls& now) {
        if (!in_use(now)) return;
        Place* free = nullptr;
        for (auto& p : places_) {
            if (p.id == id) return;
            // A controller that is charged by cable while it plays by radio is there twice. It is still only one player.
            if (p.id && !serial.empty() && p.serial == serial) return;
            if (!p.id && !free) free = &p;
        }
        if (free) *free = {id, serial};
    }
    void gone(std::uint32_t id) {
        for (auto& p : places_)
            if (p.id == id) p = {};
    }
    [[nodiscard]] std::uint32_t at(unsigned port) const { return port < count ? places_[port].id : 0; } // 0: nobody

private:
    struct Place {
        std::uint32_t id = 0;
        std::string serial;
    };
    std::array<Place, count> places_;
};

} // namespace platform
