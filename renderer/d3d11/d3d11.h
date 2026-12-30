// Draws with Direct3D 11 (feature level 11_0, Windows 10 and later), at any whole multiple of the game's resolution.
// Owns no window and no global state. Everything runs on the thread that owns the device's immediate context.
#pragma once

#include "display.h"
#include "memory.h"
#include "palette.h"
#include "state.h"
#include "window/look.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11RenderTargetView;

namespace renderer {

class Replacements;

// The device is gone (driver update, card removed ...). Make a new device and a new Direct3D11 with the same Memory: the
// next pictures of the game fill it again. Only show(), show_again(), capture() and write_back() throw it. The calls of a list do nothing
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
    class Work;
public:
    static constexpr unsigned highest_scale = 8;

    // `memory` is what the GS's memory holds at the start. It is only brought up to date when a list reads it back, or by
    // write_back().
    // `exact`, only at factor 1: a copied picture that is shifted by half a pixel mixes a column and a line into its edge that do not belong to
    // it, and so do textures whose region is one line too large. To have them as the console, the processor often has to wait for the card.
    // Without it they are left out, as at every other factor.
    // `replacements`: pictures in place of the game's textures (replacements.h). Null: there are none, and nobody looks for any.
    Direct3D11(ID3D11Device* device, Memory& memory, unsigned scale, bool exact = true, std::shared_ptr<Replacements> replacements = nullptr);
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
    void show(const Display&, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look = {});
    // The same once more, while the game stands still. It does not count as another field for woven_film(), and neither does capture().
    void show_again(const Display&, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look = {});
    // The picture as the game has it, for photos, films and tests: without a look, and slanted surfaces as on the console.
    void capture(const Display&, ID3D11RenderTargetView* to, const Rectangle& where);
    void not_shown(); // in place of show() when nobody wants to see the picture: it counts all the same for woven_film()

    // Slanted surfaces for the player: 0, or of how many texels a pixel there may show the mean, up to 16. Everything is drawn twice then, once for
    // the game and once for the player. If the card cannot go on with that, only the game's picture is left, and slanted_problem() says why, once.
    // Extra distant scenery shares this private picture, even with filtering off.
    void set_slanted(unsigned limit, bool farther = false);
    [[nodiscard]] std::string slanted_problem();

    void write_back(); // everything the card has drawn goes into the memory: before a new object with another scale
    // The GS's palette memory lies beside its 4 MB, and games load a palette once and use it for many pictures. A new object
    // needs it from the old one. After a loss it is what the processor has of it.
    [[nodiscard]] PaletteMemory palettes();
    void set_palettes(const PaletteMemory& palettes);
    // And if a list has asked for a picture and not fetched it yet: what finish_download() of the old one gives, the new one gives as well.
    void set_download(std::vector<std::uint8_t> picture);
    // The extra targets can follow lists and show a picture. They cannot advance a field,
    // send bytes back to the game, replace the card or change the filtering.
    class Follower final : public Backend {
    public:
        ~Follower() override;
        void draw(const Draw&) override;
        void upload(const Upload&) override;
        void copy(const Copy&) override;
        void load_palette(const PaletteLoad&) override;
        void flush_textures() override {}
        void woven_film() override;
        void capture(const Display&, ID3D11RenderTargetView* to, const Rectangle& where);
        void show_again(const Display&, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look = {});
        Follower& for_replay();

    private:
        friend class Direct3D11;
        friend struct CheckFollower; // the synthetic comparisons inspect the private memory
        enum class Purpose { slanted, replay };
        Follower(Work& base, Purpose purpose);
        static Follower& save(std::unique_ptr<Follower>& to, Work& source, unsigned woven);
        std::vector<std::uint8_t> download(const Area&) override;
        using Backend::start_download;
        using Backend::finish_download;
        Memory memory_;
        std::unique_ptr<Work> view_;
        std::unique_ptr<Follower> next_;
    };

    Follower& for_replay(bool clean = false);
    Follower* replay() const { return replay_.get(); }
    void drop_replay();
    void forget();     // the memory has been changed by somebody else: use nothing older

    // Since the last call. A reading back makes the processor wait for the card; ordinary pictures have none. `draws` are those of the game,
    // everything else is also counted when it is done a second time for slanted surfaces.
    struct Counts {
        std::uint32_t draws = 0, uploads = 0, target_copies = 0, targets_loaded = 0, read_backs = 0;
        std::uint64_t uploaded_bytes = 0;
    };
    [[nodiscard]] Counts take_counts();

    // What lives longer than one picture in each live cache. `made` and `dropped` count from the start of that cache.
    struct Kept {
        struct Group {
            std::size_t number = 0, bytes = 0;
            std::uint64_t made = 0, dropped = 0;
            Group operator+(const Group& other) const {
                return {number + other.number, bytes + other.bytes, made + other.made, dropped + other.dropped};
            }
        };
        Group textures, palettes, targets, uploads; // uploads lie in main memory, the rest on the card
    };
    [[nodiscard]] Kept kept() const;
    [[nodiscard]] Kept::Group textures_kept() const; // constant time, on the drawing thread

private:
    struct OfDevice;
    template <class Call> void both(Call call);
    template <class Call> void for_the_player(Call call);
    std::unique_ptr<Work> work_;
    std::unique_ptr<Follower> filtered_; // while surfaces are sharpened
    std::string slanted_problem_;
    std::unique_ptr<Follower> replay_;
};

} // namespace renderer
