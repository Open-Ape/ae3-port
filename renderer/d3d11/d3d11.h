// Draws with Direct3D 11 (feature level 11_0, Windows 10 and later), at any whole multiple of the game's resolution.
// Owns no window and no global state. Everything runs on the thread that owns the device's immediate context.
#pragma once

#include "display.h"
#include "memory.h"
#include "palette.h"
#include "state.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

struct ID3D11Device;
struct ID3D11RenderTargetView;

namespace renderer {

// The device is gone (driver update, card removed ...). Make a new device and a new Direct3D11 with the same Memory: the
// next pictures of the game fill it again. Only show() and write_back() throw it. The calls of a list do nothing
// once the device is gone, so the list, and what it leaves to the next one, stays in step. In a player's game that is so
// for everything else that Direct3D refuses as well; a strict one (common/oddities.h) gets the exception from the call.
struct DeviceLost : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// The card, or Windows, has no memory for something. With a smaller scale there may be room.
struct NoRoom : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Rectangle {
    std::uint32_t x = 0, y = 0, width = 0, height = 0;
};

class Direct3D11 final : public Backend {
public:
    static constexpr unsigned highest_scale = 8;

    // `memory` is what the GS's memory holds at the start. It is only brought up to date when a list reads it back, or by
    // write_back().
    // `exact`, only at factor 1: a copied picture that is shifted by half a pixel mixes a column and a line into its edge that do not belong to
    // it, and so do textures whose region is one line too large. To have them as the console, the processor often has to wait for the card.
    // Without it they are left out, as at every other factor.
    Direct3D11(ID3D11Device* device, Memory& memory, unsigned scale, bool exact = true);
    ~Direct3D11() override;

    void draw(const Draw&) override;
    void upload(const Upload&) override;
    void copy(const Copy&) override;
    [[nodiscard]] std::vector<std::uint8_t> download(const Area&) override;
    void start_download(const Area&) override; // does not wait for the card if the picture lies in a target
    [[nodiscard]] std::vector<std::uint8_t> finish_download() override;
    void load_palette(const PaletteLoad&) override;
    void flush_textures() override {} // textures always show what the memory holds now
    void woven_film() override; // the next pictures that are shown have the lines of their own field only, and between them the mean of the two beside

    // Draws the shown picture, all lines of it, into a part of `to`, for example the back buffer of a swap chain. The rest
    // of `to` stays as it is. If the game has moved the picture on the television, it is moved from there by as much.
    void show(const Display&, ID3D11RenderTargetView* to, const Rectangle& where);
    void not_shown(); // in place of show() when nobody wants to see the picture: it counts all the same for woven_film()

    void write_back(); // everything the card has drawn goes into the memory: before a new object with another scale
    // The GS's palette memory lies beside its 4 MB, and games load a palette once and use it for many pictures. A new object
    // needs it from the old one. After a loss it is what the processor has of it.
    [[nodiscard]] PaletteMemory palettes();
    void set_palettes(const PaletteMemory& palettes);
    // And if a list has asked for a picture and not fetched it yet: what finish_download() of the old one gives, the new one gives as well.
    void set_download(std::vector<std::uint8_t> picture);
    void forget();     // the memory has been changed by somebody else: use nothing older

    // Since the last call. A reading back makes the processor wait for the card; ordinary pictures have none.
    struct Counts {
        std::uint32_t draws = 0, uploads = 0, target_copies = 0, targets_loaded = 0, read_backs = 0;
        std::uint64_t uploaded_bytes = 0;
    };
    [[nodiscard]] Counts take_counts();

    // What lives longer than one picture, now. `made` and `dropped` count from the start.
    struct Kept {
        struct Group {
            std::size_t number = 0, bytes = 0;
            std::uint64_t made = 0, dropped = 0;
        };
        Group textures, palettes, targets, uploads; // uploads lie in main memory, the rest on the card
    };
    [[nodiscard]] Kept kept() const;

private:
    class Work;
    std::unique_ptr<Work> work_;
};

} // namespace renderer
