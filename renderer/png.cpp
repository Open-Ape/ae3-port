#include "png.h"
#include "picture_file.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>

void write_png(const std::string& name, const renderer::Image& image) {
    const auto file = renderer::packed_png(image.width, image.height, image.rgba, {}, 0);
    try {
        std::ofstream output;
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output.open(std::filesystem::path(name), std::ios::binary);
        output.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        output.close();
    } catch (const std::system_error&) {
        throw std::runtime_error("cannot write the PNG file");
    }
}
