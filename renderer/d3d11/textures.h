// The game's own textures and palettes, unpacked for the card and kept until something writes to their place.
#pragma once

#include "by_use.h"
#include "mirror.h"
#include "pipeline.h"
#include "targets.h"

#include "palette.h"
#include "replacements.h"

#include <deque>
#include <optional>
#include <span>
#include <unordered_map>

namespace renderer::d3d11 {

struct Loaded {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    std::vector<BlockUse> blocks;
    std::vector<Parts> holes; // of each block, what only the card had when this was loaded: no draw had read it. Empty if there is none
    std::uint64_t time = 0, last_use = 0;
    std::uint32_t lowest_alpha = 0, highest_alpha = 0; // of colours
    std::size_t bytes = 0;
    std::uint32_t width = 0, height = 0;
    // For finished textures: what was sent, unless that is finished already, and its sum
    std::vector<std::uint8_t> texels;
    std::uint64_t content = 0;
    std::uint64_t counting_since = 0; // new palettes for it, and from which use on they are counted
    std::uint32_t new_palettes = 0;
    // If a mod has a picture for it, or somebody wants it in a file: what is known of it there, and how much of it one upload has brought. Null for all others
    Replacements::Texture* known = nullptr;
    std::uint32_t sent_width = 0, sent_height = 0;
};

// A texture as the shader wants it: with its palette applied, and the alpha that the state gives to 16-bit and 24-bit
// colours. The card can filter it by itself.
struct Finished {
    ComPtr<ID3D11ShaderResourceView> view;
    bool reductions = false; // every smaller picture is a box reduction, with constant alpha throughout
    std::uint32_t lowest_alpha = 255, highest_alpha = 0;
    std::size_t bytes = 0;
    std::uint64_t last_use = 0;
};
struct AlphaExpansion {
    std::uint32_t bits = 8; // 8: as it is, 1, or 0: none
    std::uint8_t alpha0 = 0, alpha1 = 0;
    bool black_is_clear = false;
    [[nodiscard]] std::uint32_t expanded(std::uint32_t c) const {
        if (bits == 8) return c;
        const bool set = bits == 1 && c >> 31;
        const std::uint32_t a = set ? alpha1 : black_is_clear && !(c & 0xFFFFFF) ? 0 : alpha0;
        return (c & 0xFFFFFF) | a << 24;
    }
    [[nodiscard]] std::uint32_t number() const { // another one for each way
        return bits | std::uint32_t{alpha0} << 8 | std::uint32_t{alpha1} << 16 | std::uint32_t{black_is_clear} << 24;
    }
};

class Textures {
public:
    Textures(Pipeline& pipeline, Mirror& mirror, Direct3D11::Counts& counts, Replacements* replacements)
        : pipeline_(pipeline), mirror_(mirror), counts_(counts), replacements_(replacements) {}

    // Indices as R8_UINT, colours as RGBA with 16-bit ones made wider and the alpha as it lies in the memory.
    // `read`: what the draw reads of it. Everything else may be wrong, and what lies far enough below that is missing.
    [[nodiscard]] Loaded& get(Format format, std::uint32_t block, std::uint32_t width64, std::uint32_t width,
                              std::uint32_t height, const PixelRect& read);
    // `colours`: the palette, of an indexed texture, and its sum. Nothing if the texture gets new palettes all the time:
    // then applying them in the shader is cheaper. The result is valid until the next call.
    // `smaller`: its smaller pictures, each half as large as the one before. `needed`: also with new palettes all the time.
    [[nodiscard]] const Finished* finished(Loaded& t, std::span<Loaded* const> smaller, const std::array<std::uint32_t, 256>* colours, std::uint64_t palette,
                                           const AlphaExpansion& alpha, bool needed = false);
    // If there is still too much, and nothing new comes that would take its place, a few go that no field has used for a second.
    const Finished& scenery(const SceneryImage& image);
    void field_ends();
    void invalidate_places() { placed_.each([](Loaded& t) { t.time = 0; }); }
    [[nodiscard]] Direct3D11::Kept::Group kept() const { // those on the card
        return {static_cast<std::size_t>(made_ - dropped_), bytes_ + finished_bytes_, made_, dropped_};
    }

private:
    void look_for_name(Loaded& t, const Picture* picture) const;
    void make(Loaded& t, Format format, std::uint32_t width, std::uint32_t height);
    void send(Loaded& t, Format format, std::uint32_t width);
    [[nodiscard]] bool drop_oldest(); // false if the draw needs all of them
    void drop_spare();
    // A film brings a new picture with every second field, so an age alone does not limit what is kept. Finished ones have as much room again.
    // Those that nobody has used for the longest time make room, and only a few at once: a driver can take a millisecond for each. Some small ones do not make
    // enough room for a large one, so for a moment it can be more, but never more than a quarter.
    static constexpr std::size_t most_bytes = 128u << 20, most_textures = 8192;
    static constexpr int most_dropped = 32;
    // Whether one more has to go when `dropped` have gone for this new one, and with it there would be so many
    static constexpr bool too_many(int dropped, std::size_t bytes, std::size_t textures) {
        return dropped < most_dropped ? bytes > most_bytes || textures > most_textures : bytes > most_bytes + most_bytes / 4;
    }
    static constexpr std::size_t most_spare = 4;

    Pipeline& pipeline_;
    Mirror& mirror_;
    Direct3D11::Counts& counts_;
    Replacements* replacements_; // pictures of mods. Null: there are none
    // Games send many textures one after another to the same place. So what one upload brought is known by its content, and
    // only everything else by its place.
    ByUse<std::array<std::uint64_t, 7>, Loaded> sent_;
    ByUse<std::array<std::uint32_t, 5>, Loaded> placed_;
    std::deque<Loaded> spare_; // the last ones that have been dropped, for new ones of the same shape
    std::vector<std::uint8_t> texels_; // of the one that is being unpacked
    std::size_t bytes_ = 0;
    std::uint64_t uses_ = 0, made_ = 0, dropped_ = 0, fields_ = 0;
    std::array<std::uint64_t, 60> uses_at_{}; // uses_ at the end of each of the last fields
    ByUse<std::array<std::uint64_t, 3>, Finished> finished_; // by the sums of texels and palette, and the alpha
    std::vector<std::uint32_t> colours_; // of the one that is being finished
    std::size_t finished_bytes_ = 0;
};

class Palettes {
public:
    Palettes(Pipeline& pipeline, Mirror& mirror, Targets& targets, unsigned scale, Direct3D11::Counts& counts);

    void load(const PaletteLoad& load);
    struct Row {
        std::uint32_t row = 0, lowest_alpha = 255, highest_alpha = 0; // before the expansion of 16-bit and 24-bit colours
        const std::array<std::uint32_t, 256>* colours = nullptr; // valid until the next palette is asked for
        std::uint64_t sum = 0; // palette_sum()
    };
    // `alpha`: whether the draw uses the palette's. Without it nobody waits for an alpha that only the card has, and it can be wrong.
    [[nodiscard]] Row row(const PaletteUse& use, bool four_bit, bool alpha);
    [[nodiscard]] const PaletteMemory& memory() const { return memory_; }
    void set_memory(const PaletteMemory& memory) { from_card_.fill(0), any_from_card_ = false, last_use_.reset(), memory_ = memory; }
    void finish_waiting(); // brings all colours that only the card has
    void copy_from(const Palettes& source);
    [[nodiscard]] ID3D11ShaderResourceView* view() const { return view_.Get(); }
    [[nodiscard]] Direct3D11::Kept::Group kept() const { return {known_.size(), std::size_t{rows} * 1024, made_, made_ - known_.size()}; }

private:
    // Colours that the card has drawn. Games load palettes they never use, often from the picture itself, and 256 colours where they have
    // sent only 16, into a place where a picture was before. So these colours are only put aside, and the processor waits for them when a
    // draw needs them. Games also send a palette without its alpha, load it with one, and never use that: then only the alpha is the card's.
    struct Aside {
        PaletteLoad load;
        ComPtr<ID3D11Texture2D> colours;
        std::uint64_t time = 0; // the mirror's
    };
    [[nodiscard]] std::uint16_t put_aside(const PaletteLoad& load, std::span<const BlockUse> blocks); // its number, or 0 if that is not possible
    void bring(std::uint16_t mark); // as it stands in from_card_
    // What a load has brought, by its place: most are done again for every picture.
    struct Done {
        PaletteLoad load;
        std::vector<BlockUse> blocks;
        std::uint64_t time = 0; // of the colours; 0: there are none yet
        std::array<std::uint32_t, 256> colours;
        std::vector<std::uint32_t> places; // of the colours in the memory, in bytes, once they have been read there
        std::vector<std::uint32_t> from_card; // the colours there as the card had them at `from_card_at`, once a draw has waited for them
        std::uint64_t from_card_at = 0;
    };
    [[nodiscard]] Done& done(const PaletteLoad& load);

    static constexpr UINT rows = 1024;
    Pipeline& pipeline_;
    Mirror& mirror_;
    Targets& targets_;
    int scale_;
    Direct3D11::Counts& counts_;
    PaletteMemory memory_{};
    PaletteMemory from_card_{};  // for each half word of memory_: 0, or the number of the colours put aside in which it is
    static constexpr std::uint16_t only_alpha = 0x8000; // with that number: the blue beside the alpha is here
    bool any_from_card_ = false; // so that most palettes need not look
    std::vector<Aside> aside_;   // the first has number 1. Those that nobody names any more are for the next ones: making a texture takes long
    std::unordered_map<std::uint64_t, Done> done_;
    ComPtr<ID3D11Texture2D> texture_; // one palette in each row
    ComPtr<ID3D11ShaderResourceView> view_;
    struct Known {
        Row row;
        std::array<std::uint32_t, 256> colours;
    };
    std::unordered_map<std::uint64_t, Known> known_;
    std::uint64_t made_ = 0;
    std::optional<std::pair<PaletteUse, bool>> last_use_; // still valid for last_row_
    bool last_alpha_ = false;                             // and its alpha is right
    Row last_row_;
};

} // namespace renderer::d3d11
