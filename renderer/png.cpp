#include "png.h"
#include "picture_file.h"

#include <fstream>
#include <stdexcept>

void write_png(const std::string& name, const renderer::Image& image) {
    const auto file = renderer::packed_png(image.width, image.height, image.rgba, {}, 0);
    std::ofstream output(name, std::ios::binary);
    output.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    if (!output) throw std::runtime_error("cannot write " + name);
}
