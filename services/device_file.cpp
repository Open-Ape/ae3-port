#include "device_file.h"

#include "iso.h"

#include <memory>
#include <utility>

namespace services {

void read_device_file(Board& board, Drive& drive, const std::string& name, std::function<void(std::optional<Bytes>)> then) {
    if (name.starts_with("rom")) throw std::runtime_error("second processor: \"" + name + "\" is in the console's ROM, which is not here");
    const auto nothing = [&] { board.at(board.now(), [then] { then(std::nullopt); }); };
    if (!name.starts_with("cdrom")) return nothing();
    const auto file = IsoDirectory(board.outside()).find(name);
    if (!file || file->directory) return nothing();

    const std::uint32_t sectors = (file->size + sector_size - 1) / sector_size;
    if (sectors == 0) return board.after(0, [then = std::move(then)] { then(Bytes{}); });
    drive.when_idle([&drive, entry = *file, sectors, then = std::move(then)] {
        auto content = std::make_shared<Bytes>();
        drive.read({entry.first, sectors, sectors, sectors},
                   [content](std::uint32_t, View data) { content->assign(data.begin(), data.end()); },
                   [content, size = entry.size, then](bool good) {
                       if (!good) return then(std::nullopt);
                       content->resize(size);
                       then(std::move(*content));
                   });
    });
}

} // namespace services
