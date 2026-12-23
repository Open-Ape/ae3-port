// Shows a recorded picture, or plays a film, in a window.
//   viewer <picture or film folder> [card: nvidia, amd, intel, warp, any, best; the fastest if nothing is said] [hidden]
// Keys: 1 to 8 factor, Space pause, arrows one step forward or back, Alt+Enter full screen, Esc leave.
// hidden: opens nothing, plays for some seconds at factors 1 to 4 and prints the fields a second and the title.
#include "device.h"
#include "film.h"
#include "player.h"
#include "recording.h"
#include "calls.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>

using namespace renderer;

namespace {

// A recorded picture. Plays the lists of its last field again and again; single steps go through all its lists.
class Picture final : public Source {
public:
    explicit Picture(const std::filesystem::path& folder) {
        const auto lists = list_folders(folder);
        first_ = lists.size() - 1;
        while (first_ && StateFile(lists[first_ - 1]).field() == StateFile(lists.back()).field()) --first_;
        start_ = read_file(lists.front() / "vram.bin", Memory::size);
        for (const auto& list : lists) {
            auto calls = std::make_unique<KeptCalls>();
            Recording(list, *calls).run();
            lists_.push_back(std::move(calls));
        }
        display_ = decode_display(StateFile(folder / "shown0").display());
    }
    void start(Memory& memory) override { std::ranges::copy(start_, memory.bytes().begin()), done_ = 0; }
    std::optional<Display> next(Backend& backend) override {
        if (done_ >= first_) done_ = first_; // the lists of earlier fields run once, for what they leave in the memory
        while (done_ < lists_.size()) lists_[done_++]->repeat(backend);
        return display_;
    }
    std::optional<Display> step(Backend& backend) override {
        if (done_ == lists_.size()) return {};
        lists_[done_++]->repeat(backend);
        return display_;
    }
    std::size_t position() const override { return done_; }

private:
    std::vector<std::uint8_t> start_;
    std::vector<std::unique_ptr<KeptCalls>> lists_;
    std::size_t first_ = 0, done_ = 0;
    Display display_;
};

// A film, once from its start to its end. A step is a whole field.
class FilmSource final : public Source {
public:
    explicit FilmSource(std::filesystem::path folder)
        : folder_(std::move(folder)), start_(read_file(folder_ / "start" / "vram.bin", Memory::size)) {}
    void start(Memory& memory) override {
        std::ranges::copy(start_, memory.bytes().begin());
        film_.reset(), done_ = 0;
    }
    std::optional<Display> next(Backend& backend) override {
        backend_.to = &backend;
        if (!film_) film_ = std::make_unique<Film>(folder_, backend_);
        FilmRecord record;
        while (film_->next(record)) {
            if (record.kind != FilmRecord::Kind::shown) continue;
            ++done_;
            return decode_display(record.display);
        }
        return {};
    }
    std::size_t position() const override { return done_; }

private:
    // The film keeps its backend for all of its fields, the viewer makes a new one for each factor.
    struct Current final : Backend {
        void draw(const Draw& d) override { to->draw(d); }
        void upload(const Upload& u) override { to->upload(u); }
        void copy(const Copy& c) override { to->copy(c); }
        std::vector<std::uint8_t> download(const Area& a) override { return to->download(a); }
        void start_download(const Area& a) override { to->start_download(a); }
        std::vector<std::uint8_t> finish_download() override { return to->finish_download(); }
        void load_palette(const PaletteLoad& p) override { to->load_palette(p); }
        void flush_textures() override { to->flush_textures(); }
        Backend* to = nullptr;
    };
    std::filesystem::path folder_;
    std::vector<std::uint8_t> start_;
    Current backend_;
    std::unique_ptr<Film> film_;
    std::size_t done_ = 0;
};

std::unique_ptr<Source> open(const std::filesystem::path& folder) {
    if (std::filesystem::exists(folder / "film.bin")) return std::make_unique<FilmSource>(folder);
    return std::make_unique<Picture>(folder);
}

} // namespace

int main(int count, char** arguments) try {
    if (count < 2 || count > 4 || (count > 3 && arguments[3] != std::string("hidden")))
        throw std::runtime_error("usage: viewer <picture or film folder> [card] [hidden]");
    const std::filesystem::path folder = arguments[1];
    const std::string card = count > 2 ? arguments[2] : "best";
    const bool hidden = count > 3;
    const auto source = open(folder);
    Window::Options options;
    options.title = std::filesystem::canonical(folder).filename().wstring();
    options.hidden = hidden;
    bool had_card = false;
    const auto make = [&] {
        const auto device = card == "best" ? make_best_device(had_card) : make_device(card, false);
        had_card = name_of(device.Get()).find("Microsoft") == std::string::npos;
        return device;
    };
    Player player(*source, make, options);
    if (!hidden) {
        player.run();
        return 0;
    }
    for (unsigned factor = 1; factor <= 4; ++factor) {
        PostMessageW(player.window().handle(), WM_KEYDOWN, '0' + factor, 1);
        const auto turn = [&] { // a film that has ended begins again
            if (player.paused()) PostMessageW(player.window().handle(), WM_KEYDOWN, VK_SPACE, 1);
            (void)player.turn();
        };
        for (int i = 0; i < 20; ++i) turn(); // warming up
        const auto fields = player.fields();
        const double from = Presenter::now();
        while (Presenter::now() - from < 2.5) turn();
        const double rate = static_cast<double>(player.fields() - fields) / (Presenter::now() - from);
        wchar_t title[256];
        GetWindowTextW(player.window().handle(), title, 256);
        std::printf("%.2f fields a second: %ls\n", rate, title);
    }
} catch (const std::exception& error) {
    std::cerr << "viewer: " << error.what() << '\n';
    return 2;
}
