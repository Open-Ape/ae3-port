// The sums by which a mod names a texture of the game (replacements.h). Other people's files carry these numbers in their names, so what these two functions
// give never changes again. If the renderer wants another sum for its own use one day, it gets a function of its own. docs/mods/FORMATS.md describes both for
// tools that work without this library, and tests/replacements_tests.cpp has values. Any thread can call them.
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace renderer {

// Texture sum 1: over the bytes of an upload, row by row as the game has sent them. 128 bits: two different pictures of a game never have the same.
[[nodiscard]] std::array<std::uint64_t, 2> texture_sum(std::span<const std::uint8_t> data);

// Palette sum 1: over the 16 or 256 colours, red in the lowest byte and the alpha of the console in the highest. Those of 16 bits are made wider first.
[[nodiscard]] std::uint64_t palette_sum(std::span<const std::uint32_t> colours);

} // namespace renderer
