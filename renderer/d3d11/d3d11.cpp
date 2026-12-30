#include "d3d11.h"
#include "work.h"

#include "bytes.h"

#include <algorithm>
#include <utility>

namespace renderer {

using namespace d3d11;

Direct3D11::Follower::Follower(Work& base, Purpose purpose)
    : memory_(purpose == Purpose::slanted ? base.console_memory : Memory{}),
      view_(std::make_unique<Work>(base.of_device, memory_, static_cast<unsigned>(base.scale), base.exact_edges,
                                  purpose == Purpose::slanted ? Texels::Requests::allow : Texels::Requests::shown_only)) {
    if (purpose == Purpose::slanted) {
        view_->palettes.set_memory(base.palettes.memory());
        view_->pipeline.make_slanted();
        if (view_->replaced) view_->replaced->make_slanted();
    }
}
Direct3D11::Follower::~Follower() = default;

void Direct3D11::Follower::draw(const Draw& d) {
    if (d.state.original_only && view_->farther) return;
    if (!d.scenery_only || view_->farther) view_->steady([&] { view_->draw(d); });
}
void Direct3D11::Follower::upload(const Upload& u) { view_->steady([&] { (void)view_->mirror.upload(u); }); }
void Direct3D11::Follower::copy(const Copy& c) { view_->steady([&] { view_->copy(c); }); }
void Direct3D11::Follower::load_palette(const PaletteLoad& p) { view_->steady([&] { view_->palettes.load(p); }); }
void Direct3D11::Follower::woven_film() { view_->woven = 4; }
std::vector<std::uint8_t> Direct3D11::Follower::download(const Area&) {
    throw std::logic_error("A private picture cannot supply a download to the game");
}
void Direct3D11::Follower::capture(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where) {
    show_again(display, to, where);
}
void Direct3D11::Follower::show_again(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look) {
    view_->tell_loss();
    view_->show(display, to, where, look, view_->woven && display.interlaced);
}

Direct3D11::Direct3D11(ID3D11Device* device, Memory& memory, unsigned scale, bool exact, std::shared_ptr<Replacements> replacements) {
    if (!device || scale < 1 || scale > highest_scale) throw std::invalid_argument("Direct3D 11: scale from 1 to 8");
    work_ = std::make_unique<Work>(std::make_shared<OfDevice>(device, std::move(replacements)), memory, scale, exact);
}
Direct3D11::~Direct3D11() = default;

Direct3D11::Follower& Direct3D11::for_replay(bool clean) {
    return Follower::save(replay_, filtered_ && !clean ? *filtered_->view_ : *work_, work_->woven);
}
Direct3D11::Follower& Direct3D11::Follower::for_replay() { return save(next_, *view_, view_->woven); }

Direct3D11::Follower& Direct3D11::Follower::save(std::unique_ptr<Follower>& to, Work& source, unsigned woven) {
    source.tell_loss();
    source.pipeline.unbind();
    if (!to) to.reset(new Follower(source, Purpose::replay));
    auto& copy = *to->view_;
    copy.slanted = source.slanted;
    copy.farther = source.farther;
    copy.woven = woven;
    copy.textures.field_ends();
    copy.textures.invalidate_places();
    copy.mirror.copy_from(source.mirror);
    copy.targets.copy_from(source.targets);
    copy.palettes.copy_from(source.palettes);
    return *to;
}

void Direct3D11::drop_replay() { replay_.reset(); }

void Direct3D11::set_slanted(unsigned limit, bool farther) {
    slanted_problem_.clear();
    if (limit < 2 && !farther) return filtered_.reset();
    if (!filtered_) {
        work_->steady([&] {
            work_->mirror.write_back(); // once when switched on in the middle of a game
            work_->palettes.finish_waiting();
        });
        if (work_->lost()) return;
        for_the_player([&] { filtered_.reset(new Follower(*work_, Follower::Purpose::slanted)); });
    }
    if (filtered_) {
        filtered_->view_->slanted = limit >= 2 ? std::min(limit, 16u) : 0;
        filtered_->view_->farther = farther;
    }
}
std::string Direct3D11::slanted_problem() { return std::exchange(slanted_problem_, {}); }

// The second set is an extra. Where the card has no room for it, or refuses something in it, it goes, and the player sees the game's own pictures
// from then on. Only a card that is gone is gone for both.
template <class Call> void Direct3D11::for_the_player(Call call) {
    try {
        call();
    } catch (const DeviceLost&) {
        work_->lose();
        filtered_.reset();
    } catch (const std::exception& problem) {
        if (ae3::oddities.strict()) throw;
        slanted_problem_ = problem.what();
        filtered_.reset();
    }
}

template <class Call> void Direct3D11::both(Call call) {
    work_->steady([&] { call(*work_); });
    if (filtered_) for_the_player([&] { call(*filtered_->view_); });
}

void Direct3D11::draw(const Draw& d) {
    if (d.state.original_only && filtered_ && filtered_->view_->farther)
        return work_->steady([&] { work_->draw(d); });
    if (!d.scenery_only) return both([&](Work& w) { w.draw(d); });
    if (filtered_ && filtered_->view_->farther) for_the_player([&] { filtered_->view_->draw(d); });
}
void Direct3D11::upload(const Upload& u) { both([&](Work& w) { (void)w.mirror.upload(u); }); }
void Direct3D11::copy(const Copy& c) { both([&](Work& w) { w.copy(c); }); }
void Direct3D11::load_palette(const PaletteLoad& p) { both([&](Work& w) { w.palettes.load(p); }); }

void Direct3D11::woven_film() { work_->woven = 4; } // each picture of a film is there for two fields, and one or two are on their way
void Direct3D11::not_shown() {
    work_->field_ends();
    if (filtered_) filtered_->view_->field_ends();
    if (work_->replaced) work_->replaced->pictures->field_ends(); // both have the same
}

std::vector<std::uint8_t> Direct3D11::download(const Area& from) {
    work_->steady([&] { (void)work_->mirror.read(blocks_of(from)); });
    return read_area(work_->console_memory, from); // after a loss the last bytes that were there
}

void Direct3D11::start_download(const Area& from) {
    work_->download_from_before.reset(), (void)work_->take_downloaded(); // nobody has asked for the one before
    work_->last_download = from;
    work_->steady([&] { work_->start_download(from); });
}
std::vector<std::uint8_t> Direct3D11::finish_download() {
    if (auto before = std::exchange(work_->download_from_before, {})) return std::move(*before);
    const auto from = std::exchange(work_->last_download, {});
    auto data = work_->take_downloaded();
    if (!data.empty()) return data; // no loss can take it away any more
    work_->steady([&] { data = work_->finish_download(); });
    return work_->lost() && from ? read_area(work_->console_memory, *from) : data;
}

void Direct3D11::capture(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where) {
    work_->tell_loss();
    work_->show(display, to, where, {}, work_->woven && display.interlaced);
}
void Direct3D11::show_again(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look) {
    const bool one_field = work_->woven && display.interlaced;
    if (filtered_ && !work_->lost()) for_the_player([&] { filtered_->view_->show(display, to, where, look, one_field); });
    work_->tell_loss();
    if (!filtered_) work_->show(display, to, where, look, one_field);
}
void Direct3D11::show(const Display& display, ID3D11RenderTargetView* to, const Rectangle& where, const Look& look) {
    show_again(display, to, where, look);
    if (display.picture.width && display.picture.height && where.width && where.height) not_shown();
}
void Direct3D11::write_back() {
    work_->tell_loss();
    work_->mirror.write_back();
}
PaletteMemory Direct3D11::palettes() {
    work_->steady([&] { work_->palettes.finish_waiting(); });
    return work_->palettes.memory();
}
void Direct3D11::set_palettes(const PaletteMemory& palettes) {
    both([&](Work& w) { w.palettes.set_memory(palettes); });
}
void Direct3D11::set_download(std::vector<std::uint8_t> picture) { work_->download_from_before = std::move(picture); }
void Direct3D11::forget() {
    if (filtered_) filtered_->memory_ = work_->console_memory;
    both([](Work& w) { w.targets.forget(), w.mirror.forget(); });
}
Direct3D11::Kept::Group Direct3D11::textures_kept() const {
    const auto base = work_->textures.kept();
    return filtered_ ? base + filtered_->view_->textures.kept() : base;
}
Direct3D11::Kept Direct3D11::kept() const {
    Kept result{work_->textures.kept(), work_->palettes.kept(), work_->targets.kept(), work_->mirror.kept()};
    if (!filtered_) return result;
    const Work& view = *filtered_->view_;
    return {result.textures + view.textures.kept(), result.palettes + view.palettes.kept(),
            result.targets + view.targets.kept(), result.uploads + view.mirror.kept()};
}
Direct3D11::Counts Direct3D11::take_counts() {
    auto result = std::exchange(work_->counts, {});
    if (!filtered_) return result;
    const auto more = std::exchange(filtered_->view_->counts, {}); // work for the card all the same, but the game has asked for each draw only once
    result.uploads += more.uploads, result.target_copies += more.target_copies, result.targets_loaded += more.targets_loaded;
    result.read_backs += more.read_backs, result.uploaded_bytes += more.uploaded_bytes;
    return result;
}

} // namespace renderer
