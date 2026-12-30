#pragma once

#include "d3d11.h"
#include "geometry.h"
#include "layers.h"
#include "oddities.h"
#include "texels.h"

#include <exception>
#include <optional>
#include <utility>

namespace renderer {

// What all sets of pictures on one device have in common
struct Direct3D11::OfDevice {
    d3d11::Pipeline pipeline;
    std::optional<d3d11::Replaced> replaced; // only if there are pictures of mods
    OfDevice(ID3D11Device* device, std::shared_ptr<Replacements> replacements) : pipeline(device) {
        if (replacements) replaced.emplace(pipeline, std::move(replacements));
    }
};

class Direct3D11::Work {
public:
    Work(std::shared_ptr<OfDevice> device, Memory& memory, unsigned scale, bool exact, d3d11::Texels::Requests requests = d3d11::Texels::Requests::allow);

    void draw(const Draw& d);
    void copy(const Copy& c);
    void show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look, bool one_field);
    void start_download(const Area& from);
    [[nodiscard]] std::vector<std::uint8_t> finish_download();
    [[nodiscard]] std::vector<std::uint8_t> take_downloaded() { return std::exchange(downloaded_, {}); } // what is in main memory already

    // Runs a call of a list. If the device is gone, or refuses something, the call is left out, and show() tells it later.
    template <class Call>
    void steady(Call&& call) {
        if (lost_) return;
        try {
            call();
        } catch (const DeviceLost&) {
            lost_ = std::current_exception();
        } catch (const std::exception&) {
            if (ae3::oddities.strict()) throw;
            lost_ = std::current_exception();
        }
    }
    void tell_loss() const {
        if (lost_) std::rethrow_exception(lost_);
    }
    [[nodiscard]] bool lost() const { return lost_ != nullptr; }
    void lose() { lost_ = std::current_exception(); } // while somebody else catches it

    const int scale;
    const bool exact_edges; // of pictures that are copied: with the column and the line beside them
    Memory& console_memory;
    std::optional<Area> last_download;
    std::optional<std::vector<std::uint8_t>> download_from_before; // see set_download()
    unsigned woven = 0; // so many pictures more show one field of a film
    unsigned slanted = 0;
    bool farther = false;
    void field_ends() { woven -= woven != 0, textures.field_ends(); }
    Direct3D11::Counts counts;
    const std::shared_ptr<OfDevice> of_device;
    d3d11::Pipeline& pipeline;
    std::optional<d3d11::Replaced>& replaced;
    d3d11::Mirror mirror;
    d3d11::Targets targets;
    d3d11::Textures textures;
    d3d11::Palettes palettes;

private:
    std::exception_ptr lost_;
    d3d11::Texels texels_;
    d3d11::Shapes shapes_;
    const bool mixes_up_triangles_;
    d3d11::Layers layers_;
    std::vector<std::uint32_t> ordered_; // indices in the order of the runs
    // The last picture that the list has asked for: its bytes, or plain words that the card writes
    std::vector<std::uint8_t> downloaded_;
    d3d11::ComPtr<ID3D11Texture2D> download_;
    std::optional<Area> downloading_;
};

} // namespace renderer
