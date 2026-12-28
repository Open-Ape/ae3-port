// In window pixels, over the finished picture. The drawing thread gets a copy, never the menu itself.
#pragma once

#include "../d3d11/d3d11.h"

#include <string>
#include <vector>

namespace renderer {

struct Overlay {
    struct Plate {
        Rectangle area;
        std::uint32_t rgba;
        float radius = 0, stroke = 0;
    };
    enum class Align { left, middle, right };
    struct Text {
        std::string words; // UTF-8
        std::uint32_t x, y, height, rgba; // height: of the letters
        std::uint32_t width, room; // they stand in the middle of so much height, and become smaller where it is not enough
        Align align = Align::left;
        bool wrap = false; // into several lines
    };
    std::vector<Plate> plates;
    std::vector<Text> text;

    [[nodiscard]] bool empty() const { return plates.empty() && text.empty(); }
};

// Drawing thread, just before presenting. Keep the brushes, but no reference to a swap-chain buffer.
class OverlayPainter {
public:
    explicit OverlayPainter(ID3D11Device*);
    ~OverlayPainter();
    // Returns how many of the texts have lost their end, because they did not even fit with smaller letters: for tests.
    unsigned draw(const Overlay&, ID3D11RenderTargetView*);

private:
    struct Ink;
    std::unique_ptr<Ink> ink_;
};

} // namespace renderer
