// VU1's programs. Without arguments, checks what VectorPrograms does with input that it cannot run; needs no data of the
// game. With recorded pictures, measures how long a list takes without the drawing: the list, the programs and the packets.
//   programs [pictures/field]...
// `programs` has the form of the port, `programs_recorded` that of the recordings.
#include "recording.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace renderer;

namespace {

class Nothing final : public Backend {
public:
    void draw(const Draw&) override {}
    void upload(const Upload&) override {}
    void copy(const Copy&) override {}
    std::vector<std::uint8_t> download(const Area& a) override { return std::vector<std::uint8_t>(std::size_t{a.width} * a.height * 4); }
    void load_palette(const PaletteLoad&) override {}
    void flush_textures() override {}
};

template <class Call>
bool stops_with(const char* message, Call call) {
    std::string got = "nothing";
    try {
        call();
    } catch (const std::runtime_error& error) {
        got = error.what();
    }
    const bool right = got.find(message) != std::string::npos;
    std::printf("%s: \"%s\"\n", right ? "right" : "WRONG", got.c_str());
    return right;
}

bool check() {
    Nothing nothing;
    Packets packets(nothing);
    List list;
    const auto data = list.vu1_data();
    const std::vector<std::uint8_t> code(VectorPrograms::code_size, 0x55);
    VectorPrograms programs({}, data, packets);
    bool right = stops_with("unknown code", [&] { programs.start(0x0008, 0, 0); });
    programs.upload(0, code);
    right &= stops_with("unknown code", [&] { programs.start(0, 0, 0); });
    right &= stops_with("MSCNT", [&] { programs.resume(0, 0); });
    right &= stops_with("past the end", [&] { programs.upload(8, code); });
    right &= stops_with("multiple of 16", [&] {
        std::vector<std::uint8_t> more(data.size() + 16);
        const auto skip = (17 - reinterpret_cast<std::uintptr_t>(more.data()) % 16) % 16;
        VectorPrograms unaligned({}, std::span(more).subspan(skip, data.size()), packets);
    });
    return right;
}

void measure(const std::filesystem::path& field) {
    for (const auto& folder : list_folders(field)) {
        Nothing nothing;
        Recording recording(folder, nothing);
        std::vector<double> times;
        for (int i = 0; i < 31; ++i) {
            const auto began = std::chrono::steady_clock::now();
            recording.run();
            times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
        }
        VectorPrograms programs(read_file(folder / "vu1_code.bin"), recording.list().vu1_data(), recording.packets());
        if (!stops_with("no start at address", [&] { programs.start(0x0100, 0, 0); })) throw std::runtime_error("wrong message");
        std::ranges::sort(times);
        std::printf("%s %s: %.2f ms, fastest %.2f\n", field.filename().string().c_str(), folder.filename().string().c_str(),
                    times[times.size() / 2], times.front());
    }
}

} // namespace

int main(int count, char** arguments) try {
    for (int i = 1; i < count; ++i) measure(arguments[i]);
    return count > 1 || check() ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << "programs: " << error.what() << '\n';
    return 2;
}
