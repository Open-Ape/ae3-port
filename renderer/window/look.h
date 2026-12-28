// Adjustments for the player's screen. The game always gets the original picture.
#pragma once

#include <string_view>

namespace renderer {

struct Look {
    unsigned brightness = 100, contrast = 100, colour = 100;
    enum class Television { none, soft, lines, curved } television = Television::none;

    [[nodiscard]] constexpr bool usual() const {
        return brightness == 100 && contrast == 100 && colour == 100 && television == Television::none;
    }
};

[[nodiscard]] constexpr Look::Television television_look(std::string_view name) {
    if (name == "soft") return Look::Television::soft;
    if (name == "lines") return Look::Television::lines;
    if (name == "curved") return Look::Television::curved;
    return Look::Television::none;
}

} // namespace renderer
