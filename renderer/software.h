// Draws into a Memory, pixel by pixel, with exactly the results of the console model that recorded the test pictures.
// For tests and for comparing with a graphics card: clear and right comes before fast.
#pragma once

#include "memory.h"
#include "palette.h"
#include "state.h"

#include <array>

namespace renderer {

class Software final : public Backend {
public:
    explicit Software(Memory& memory) : memory_(memory) {}

    void draw(const Draw&) override;
    void upload(const Upload&) override;
    void copy(const Copy&) override;
    [[nodiscard]] std::vector<std::uint8_t> download(const Area&) override;
    void load_palette(const PaletteLoad&) override;
    void flush_textures() override { page_ = no_page; }

private:
    struct Colour {
        std::uint8_t r, g, b, a;
    };
    void draw_point(const State&, const Vertex&);
    void draw_line(const State&, const Vertex&, const Vertex&);
    void draw_sprite(const State&, const Vertex&, const Vertex&);
    void draw_triangle(const State&, const Vertex&, const Vertex&, const Vertex&);
    void pixel(const State&, int x, int y, std::uint32_t z, Colour, std::uint8_t fog);
    [[nodiscard]] Colour blend(const Blend&, Colour source, std::uint32_t target) const;

    [[nodiscard]] Colour textured(const Texture&, Colour vertex, float u, float v);
    [[nodiscard]] std::uint32_t sample(const Texture&, float u, float v);
    [[nodiscard]] std::uint32_t texel(const Texture&, int u, int v);
    [[nodiscard]] std::uint32_t texture_pixel(Format, std::uint32_t block, std::uint32_t width64, std::uint32_t x,
                                              std::uint32_t y);
    [[nodiscard]] std::uint32_t palette_colour(const Texture&, std::uint32_t index) const;

    Memory& memory_;
    PaletteMemory palette_{};

    // The GS reads textures through a buffer of one page and does not notice when the page changes in memory.
    static constexpr std::uint32_t no_page = ~0u;
    std::uint32_t page_ = no_page;
    std::array<std::uint8_t, Memory::page_size> page_bytes_{};
};

} // namespace renderer
