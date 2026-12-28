// Pictures in files: PNG and DDS, which other people have made and mods bring along, and PNG files written for them. Any thread.
// Nothing in such a file is believed. What does not fit gives a sentence, and no memory is asked for that the picture does not need.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

namespace renderer {

// How the points lie in the bytes: with red, green, blue and alpha after one another, or in blocks of 4x4 points that a card reads as they are.
enum class Packing : std::uint8_t { none, bc1, bc3, bc7 };
[[nodiscard]] std::size_t bytes_of(Packing packing, std::uint32_t width, std::uint32_t height); // of one picture

struct FilePicture {
    std::uint32_t width = 0, height = 0;
    std::uint32_t factor = 1; // so many times as large as its texture, in both directions
    Packing packing = Packing::none;
    std::uint32_t sizes = 1;        // the picture itself and smaller ones, each half as wide and half as high as the one before
    std::vector<std::uint8_t> data; // of all sizes one after another, in rows without gaps
    std::uint32_t lowest_alpha = 255, highest_alpha = 0; // of a packed one it can be a little further from one to the other than it really is
    std::string words;              // that a PNG file has under the key of packed_png(), or none
};

constexpr std::uint32_t largest_factor = 16, largest_side = 16384; // the second: more is not possible with Direct3D 11
// With so many sizes the last one has as many points as the texture itself. The game's own smaller pictures, of which it has three at most, need as many more.
[[nodiscard]] std::uint32_t sizes_for(std::uint32_t factor);
constexpr std::uint32_t most_smaller = 3;

// The picture in the place of a texture of `width` x `height` texels. Throws std::runtime_error with the end of a sentence that begins with the name of the file:
// "is not a whole number of times as large as its texture". `room`: hears how many bytes it needs with all its sizes, before there is any memory for them. What it
// throws comes out here.
using Room = std::function<void(std::uint64_t bytes)>;
[[nodiscard]] FilePicture read_picture(const std::filesystem::path& file, std::uint32_t width, std::uint32_t height, const Room& room = {});
[[nodiscard]] FilePicture read_picture(std::istream& file, std::uint32_t width, std::uint32_t height, const Room& room = {});
// The words of a PNG file alone. None if it has none, or is no such file.
[[nodiscard]] std::string words_in(const std::filesystem::path& file);

// Makes smaller sizes of a picture that is not packed, until there are `sizes`, or the last one is a single point. Each of their points is the mean of those that
// it covers. What nearly shines through counts less for its colour, because behind the holes of a fence or of leaves lie colours that nobody should see.
void make_smaller(FilePicture& picture, std::uint32_t sizes);

// The bytes of a PNG file with 8 bits for each of red, green, blue and alpha. `words` go into it for read_picture(). Programs for pictures leave them out or alone.
[[nodiscard]] std::vector<std::uint8_t> packed_png(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> points, const std::string& words = {}, int level = 6);

} // namespace renderer
