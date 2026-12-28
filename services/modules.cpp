#include "modules.h"

#include "device_file.h"

#include <algorithm>

namespace services {
namespace {

constexpr KnownModule known[] = {
    {"file", 0xee3bacadd1acfd56, 19989, 2},    // on the Japanese disc, instead of file3
    {"dbcman", 0x1fe49e03122198fb, 15653, 0},  {"ds1o", 0x114920a77e1582a1, 9509, 0},
    {"ds2o", 0xaed3daf02415fcf5, 10973, 0},    {"file3", 0x0fae7ace4a6c7289, 21333, 2},
    {"libsd", 0x5c984764da994f25, 30085, 0},   {"mcman", 0xfcfe4f52af36f511, 96181, 2},
    {"mcserv", 0xb5d6ed9d7dab56d0, 7385, 2},   {"padman", 0x4589697f2f1d4069, 45925, 0},
    {"sg2iopm1", 0x0d5d444bbdc3d4af, 37191, 0}, {"sifcmd", 0xeea7798413ab91ba, 1465, 2},
    {"sio2d", 0x2ef1fe9d3209c0f2, 11289, 0},   {"sio2man", 0x47f770c8a7916c8c, 6641, 0},
};

// Offsets in the headers of a 32-bit ELF file.
constexpr std::size_t section_headers = 32, section_header_size = 46, section_count = 48;
constexpr std::uint32_t section_without_data = 8;
constexpr std::uint32_t own_name_section = 0x70000080; // ".iopmod": six words about the module, two bytes version, its name

constexpr std::size_t arguments_at = 260; // in the packets of functions 0 and 6
constexpr std::size_t arguments_limit = 252;

struct Section {
    std::uint32_t type, offset, size;
};

std::vector<Section> sections_of(View image) {
    std::vector<Section> sections;
    const std::uint32_t start = word(image, section_headers);
    const std::uint32_t size = get<std::uint16_t>(image, section_header_size);
    for (std::uint32_t i = 0; i < get<std::uint16_t>(image, section_count); ++i) {
        const std::size_t at = std::size_t{start} + std::size_t{i} * size;
        sections.push_back({word(image, at + 4), word(image, at + 16), word(image, at + 20)});
    }
    return sections;
}

std::string arguments_of(View sent, std::uint32_t length) {
    std::string arguments(std::min<std::size_t>(length, arguments_limit), '\0');
    for (std::size_t i = 0; i < arguments.size(); ++i) arguments[i] = static_cast<char>(get<std::uint8_t>(sent, arguments_at + i));
    return arguments;
}

} // namespace

std::uint64_t module_sum(View image) {
    std::uint64_t sum = 0xcbf29ce484222325;
    for (const std::uint8_t byte : image) sum = (sum ^ byte) * 0x100000001b3;
    return sum;
}

std::optional<std::uint32_t> module_size(View memory) {
    if (memory.size() < 52 || word(memory, 0) != 0x464C457F) return std::nullopt;
    std::uint64_t end = std::uint64_t{word(memory, section_headers)} +
                        std::uint64_t{get<std::uint16_t>(memory, section_header_size)} * get<std::uint16_t>(memory, section_count);
    for (const Section& section : sections_of(memory))
        if (section.type != section_without_data) end = std::max(end, std::uint64_t{section.offset} + section.size);
    if (end > memory.size()) return std::nullopt;
    return static_cast<std::uint32_t>(end);
}

std::string module_name(View image) {
    for (const Section& section : sections_of(image))
        if (section.type == own_name_section) return text(image, std::size_t{section.offset} + 26, section.size);
    return {};
}

const KnownModule* find_module(View image) { return find_module(module_sum(image), image.size()); }

const KnownModule* find_module(std::uint64_t sum, std::size_t size) {
    const auto module = std::ranges::find_if(known, [&](const KnownModule& m) { return m.size == size && m.sum == sum; });
    return module == std::end(known) ? nullptr : &*module;
}

void ModuleService::call(std::uint32_t called, std::uint32_t function, View sent, std::uint32_t, std::uint32_t number) {
    switch (function) {
    case 0: { // loads a module from a device by its name
        const std::string arguments = arguments_of(sent, word(sent, 0));
        return read_device_file(board_, drive_, text(sent, 8, 252), [this, arguments, number](const std::optional<Bytes>& file) {
            if (file) return start(*file, arguments, number);
            constexpr auto no_file = static_cast<std::uint32_t>(-203); // KE_NOFILE of the module loader
            board_.answer(number, words({no_file, 0}));
        });
    }
    case 2: { // sets one, two or four bytes of the second processor's memory
        const std::uint32_t power = word(sent, 4), size = 1u << (power & 3);
        if (power < 3) std::ranges::copy(sent.subspan(8, std::size_t{size}), board_.memory(word(sent, 0), size).begin());
        return board_.answer(number, words({0}));
    }
    case 3: { // reads them
        Bytes answer(4);
        const std::uint32_t size = word(sent, 4);
        if (size < 3) std::ranges::copy(board_.memory(word(sent, 0), 1u << size), answer.begin());
        return board_.answer(number, std::move(answer));
    }
    case 6: return load_from_memory(word(sent, 0), arguments_of(sent, word(sent, 4)), number);
    case 0xFF: return board_.answer(number, words({0x30303033})); // the version, "3000" as text
    // 1, 4 and 5 load a program for the main processor, 7 to 10 stop modules and look for them. The game does neither.
    default: unknown(called, function);
    }
}

void ModuleService::load_from_memory(std::uint32_t address, const std::string& arguments, std::uint32_t number) {
    const std::uint32_t place = address & 0x1FFFFFFF;
    const View memory = place < ae3::SecondProcessor::memory_size
                            ? View(board_.memory(place, ae3::SecondProcessor::memory_size - place)) : View{};
    start(memory, arguments, number);
}

// `memory` begins with the image and may be longer.
void ModuleService::start(View memory, const std::string& arguments, std::uint32_t number) {
    const auto size = module_size(memory);
    if (!size) {
        constexpr auto not_a_module = static_cast<std::uint32_t>(-201); // KE_ILLEGAL_OBJECT of the module loader
        return board_.answer(number, words({not_a_module, 0}));
    }
    const View image = memory.first(*size);
    const KnownModule* module = find_module(image);
    if (!module)
        throw std::runtime_error("second processor: the module \"" + module_name(image) + "\" (" + std::to_string(*size) +
                                 " bytes) is none of those that are replaced here");
    started_(module->name, arguments);
    board_.answer(number, words({next_id_++, module->start_result}));
}

} // namespace services
