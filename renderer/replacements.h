// Pictures that take the place of the game's textures, and the other way round: every texture that the game shows, written into a file (docs/mods/FORMATS.md,
// "Textures"). This knows nothing of mods and nothing of Direct3D. It gets folders, a backend asks it by the name of a texture, and the backend's card makes of a
// picture what its draws need.
//
// Nobody waits for a file: a thread of its own reads the pictures, unpacks them and hands them to the card, and until one is there the game's own texture is shown.
// The thread that draws never waits for that one either: what both of them use are single numbers, and a lock that is taken only when it is free.
// The files come from strangers, so whatever is wrong with one is a sentence in the report, and the game's texture stays.
#pragma once

#include "picture_file.h"
#include "state.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace renderer {

// Which texture a picture stands for. It goes by what the game sends to the graphics chip, so it is the same in every start, and mostly on all three discs.
struct TextureName {
    std::array<std::uint64_t, 2> sum{};       // texture_sum() of the upload
    std::uint16_t width = 0, height = 0;      // of the upload. The texture that a draw makes of it can be larger or smaller
    Format format = Format::C32;              // P8, P4 or C32, in a name t8, t4, c32
    std::uint64_t palette = 0;                // palette_sum() of its colours. 0: whichever the texture gets
    bool operator==(const TextureName&) const = default;
};
[[nodiscard]] std::string text_of(const TextureName& name); // 6b52245b94702bf044f4124791af16a4-128x64-t8, and -<16 digits> behind it for one palette alone
// From the name of a file, without its folder. Behind the name comes the kind of the file, or a blank and then whatever a person wants to write. Empty: the
// file has no such name.
[[nodiscard]] std::optional<TextureName> texture_name(std::string_view file);

// In a file, an alpha of 255 is the strongest that the game's texture has at that moment (`highest`), but at least the 128 that is solid on the console.
// Written out and read again, each alpha is what it was.
[[nodiscard]] constexpr std::uint32_t alpha_on_the_console(std::uint32_t in_the_file, std::uint32_t highest) {
    return (in_the_file * std::max(highest, 128u) + 127) / 255;
}
[[nodiscard]] constexpr std::uint32_t alpha_in_a_file(std::uint32_t on_the_console, std::uint32_t highest) {
    const auto strongest = std::max(highest, 128u);
    return (on_the_console * 255 + strongest / 2) / strongest;
}

// What a card's memory cannot take, and what a card that is gone cannot take any more: see Replacements::Card.
struct CardIsFull : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct CardIsGone : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A picture as draws use it
struct ReplacementPicture {
    std::uint32_t factor = 1; // so many times as large as what the game has sent
    std::uint32_t sizes = 1;  // with the smaller ones
    std::uint32_t full = 255; // the number in it that stands for the strongest alpha of the texture
    std::uint32_t lowest_alpha = 0, highest_alpha = 255; // in the same numbers
    std::shared_ptr<const void> on_card; // what Card::make() has made of it
    std::optional<FilePicture> here;     // if there is no card, for tests
    std::uint64_t bytes = 0;
    std::uint32_t card = 0; // the number of the card for which it was made
};

class Replacements {
public:
    struct Options {
        std::vector<std::filesystem::path> folders; // with pictures, also in folders inside of them
        std::filesystem::path out;                  // each texture that the game shows goes there once, as a PNG file with its name. Empty: none does
        std::function<std::string()> area;          // which part of the game runs, for folders in `out`. Called on the drawing thread. May be missing
    };
    explicit Replacements(Options options); // finds the files and looks at their names. A folder that is not there has none
    ~Replacements();                        // finish()
    void finish();                          // writes the textures that still wait for it, and ends. Then report() and written() are complete, and the rest is of no use
    Replacements(const Replacements&) = delete;
    Replacements& operator=(const Replacements&) = delete;

    // The rest up to report() is for the drawing thread, the one that has the backend.

    // Makes of a picture what a draw needs. That is called on the thread that reads, so a large picture holds nobody up, and throws one of the two above.
    struct Card {
        virtual ~Card() = default;
        [[nodiscard]] virtual std::shared_ptr<const void> make(const FilePicture& picture) = 0;
    };
    // `device`: which card it is. Backends come and go with the scale, but as long as the card is the same, its pictures stay. `limit`: bytes for all of them together.
    // What nobody has used for the longest time goes when another one needs its room. What was used within the last second stays: a scene that needs more than there is
    // shows some of the game's own textures then, and does not read the same files again and again.
    void use(const void* device, std::shared_ptr<Card> card, std::uint64_t limit);
    // The card is lost, or another one takes over, and no backend is left: soon nothing here has hold of the device any more, and no picture is read until the next
    // use(). As long as anybody holds a lost device, the window that it has drawn into gets no other one.
    void let_go();
    void set_limit(std::uint64_t bytes);
    // The card has had no room for something of the game itself. From now on the pictures get half of what they have at the moment, whatever limit is set later.
    // False: they have so little that this helps nobody.
    [[nodiscard]] bool give_way();
    void field_ends(); // the clock of all this. Call it once for each field

    // All that is known of one texture of the game. It stays at its place as long as there are Replacements.
    struct Texture;
    // `upload`: its bytes as the game has sent them, in rows without gaps. Null: no picture has its name, and nobody wants to have it written. Then the texture goes the
    // usual way, and nothing here has to hear of it again.
    [[nodiscard]] Texture* texture(const TextureName& name, std::span<const std::uint8_t> upload);

    // A file for any palette. No request, file read or change to usage statistics.
    [[nodiscard]] bool has_picture(const TextureName& name) const;

    // A figure brings its own palette identity and strongest alpha. It has no upload in GS memory.
    [[nodiscard]] const ReplacementPicture* figure(const TextureName& name, std::uint32_t strongest, bool may_request);

    // The colours of a texture at this moment
    struct Colours {
        std::span<const std::uint32_t> palette; // 16 or 256 of them, with the alpha that the console gives them. None for a texture of 32-bit colours
        std::uint64_t sum = 0;                  // palette_sum() of the palette as it lies in the memory
        std::uint32_t expansion = 0;            // another number for each way in which 16-bit colours can get their alpha
    };
    // The strongest alpha of the texture with these colours, but at least 128
    [[nodiscard]] static std::uint32_t strongest_alpha(Texture& texture, const Colours& colours);
    // The first folder that has a picture for the texture counts, whatever the later ones have: in it the one with this palette, or else the one for every palette.
    // Only if that one is still as write_out() has made it, the next folder is asked: makers forget such files in their mods, and they say nothing.
    // Null: there is none, or it cannot be used, or it is still being read. Then ask again with the next use. What comes back stays until the next field but one ends.
    [[nodiscard]] const ReplacementPicture* find(Texture& texture, const Colours& colours);
    // Private passes can only reuse a picture already requested by the true drawing.
    [[nodiscard]] const ReplacementPicture* shown(const Texture& texture, const Colours& colours) const;

    // For `out`: with every use of a texture. Whether it has to be written with this palette. The first colours go into a file without a palette in its name. If the
    // texture looks different later, that one gets its palette into its name, and so do the files for the next eight looks.
    [[nodiscard]] bool wants(Texture& texture, std::uint64_t palette);
    void write_out(Texture& texture, const Colours& colours, std::span<const std::uint8_t> upload); // if it wants(); nobody waits for the file

    // What has become of the pictures so far, as lines for the log: for each folder, in the order of Options::folders, first "328 of 340 pictures were used", then why
    // the others were not, and what is wrong with one, as "signs/way out.png is not a whole number of times as large as its texture". Any thread
    [[nodiscard]] std::vector<std::vector<std::string>> report() const;
    [[nodiscard]] std::vector<std::string> written() const; // the same about Options::out. Nothing if that is empty. Any thread

    struct Stock { // what there is, and what there is to do. Any thread
        bool busy = false; // something that was asked for has not been read, or not been written
        std::uint64_t bytes = 0, limit = 0;
        std::size_t pictures = 0;
    };
    [[nodiscard]] Stock stock() const;

private:
    [[nodiscard]] const ReplacementPicture* find(Texture& texture, const Colours& colours, std::uint32_t known_alpha);
    struct Entry;
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace renderer
