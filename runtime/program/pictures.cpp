#include "pictures.h"

#include "clock.h"
#include "graphics.h"
#include "hardware.h"
#include "log.h"

#include "display.h"
#include "png.h"
#include "software.h"
#include "vector_programs.h"

#include <stdexcept>
#include <string>

namespace ae3 {
namespace {

constexpr std::uint64_t drawn_before = 6; // fields: the game draws one picture while it shows another

class Sometimes final : public renderer::Backend {
public:
    bool draws = false;
    explicit Sometimes(renderer::Memory &memory) : software_(memory) {}

    void draw(const renderer::Draw &d) override { if (draws && !d.scenery_only) software_.draw(d); }
    void upload(const renderer::Upload &u) override { software_.upload(u); }
    void copy(const renderer::Copy &c) override { software_.copy(c); }
    std::vector<std::uint8_t> download(const renderer::Area &a) override { return software_.download(a); }
    void load_palette(const renderer::PaletteLoad &p) override { software_.load_palette(p); }
    void flush_textures() override { software_.flush_textures(); }

private:
    renderer::Software software_;
};

} // namespace

struct Pictures::Parts {
    Parts(std::filesystem::path f, std::uint64_t e) : folder(std::move(f)), every(e) {}
    std::filesystem::path folder;
    std::uint64_t every;
    renderer::Memory memory;
    Sometimes backend{memory};
};

Pictures::Pictures(std::filesystem::path folder, std::uint64_t every) : parts_(std::make_unique<Parts>(std::move(folder), every))
{
    std::filesystem::create_directories(parts_->folder);
    graphics.use(parts_->backend, [](std::span<std::uint8_t> data, renderer::Packets &packets) {
        return std::make_unique<renderer::VectorPrograms>(std::span<const std::uint8_t>(), data, packets);
    }, true); // without a thread: field() looks into the memory
}
Pictures::~Pictures() = default;

void Pictures::field()
{
    graphics.reach(graphics.posted()); // for the messages of vector programs
    hardware.take_messages();
    const std::uint64_t now = hardware.fields();
    parts_->backend.draws = parts_->every <= drawn_before || now % parts_->every >= parts_->every - drawn_before;
    if (now % parts_->every)
        return;
    const auto &r = hardware.picture_registers(); // PMODE, SMODE1, SMODE2, SRFSH, SYNCH1, SYNCH2, SYNCV, DISPFB1, DISPLAY1, DISPFB2, DISPLAY2
    try {
        const auto image = renderer::show(parts_->memory, renderer::decode_display({r[0], r[2], r[7], r[8], r[9], r[10], PictureClock::standard() == PictureClock::Standard::pal}), now % 2 == 0);
        // A capture can be due before the game enables the display.
        if (!image.width || !image.height) {
            tell("There is no picture of field %llu yet.", static_cast<unsigned long long>(now));
            return;
        }
        const auto file = parts_->folder / ("field-" + std::to_string(1'000'000 + now).substr(1) + ".png");
        write_png(file.string(), image);
        tell("Picture %s: %u x %u", file.filename().string().c_str(), image.width, image.height);
    } catch (const std::runtime_error &problem) {
        tell("There is no picture of field %llu: %s", static_cast<unsigned long long>(now), problem.what());
    }
}

} // namespace ae3
