#include "recording.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

std::vector<std::uint8_t> read_file(const std::filesystem::path& file, std::size_t size) {
    std::ifstream input(file, std::ios::binary);
    std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(input), {}};
    if (!input || (size && data.size() != size)) throw std::runtime_error("missing or wrong size: " + file.string());
    return data;
}

StateFile::StateFile(const std::filesystem::path& folder) {
    const auto data = read_file(folder / "state.json");
    text_.assign(data.begin(), data.end());
}

std::uint64_t StateFile::number(const char* section, const std::string& name, unsigned index, int base) const {
    auto from = text_.find('"' + std::string(section) + "\":");
    if (from != std::string::npos && !name.empty()) from = text_.find('"' + name + "\":", from);
    if (from == std::string::npos) throw std::runtime_error("state.json: no " + std::string(section) + ' ' + name);
    const auto* digits = "0123456789abcdef";
    from = text_.find(':', from);
    for (;; --index) { // the index counts through nested lists as well
        from = text_.find_first_of(digits, from);
        if (from == std::string::npos) throw std::runtime_error("state.json: list too short: " + name);
        const auto end = text_.find_first_not_of(digits, from);
        if (!index) return std::stoull(text_.substr(from, end - from), nullptr, base);
        from = end;
    }
}
std::uint64_t StateFile::decimal(const char* section, const std::string& name, unsigned index) const {
    return number(section, name, index, 10);
}
std::uint64_t StateFile::hex(const char* section, const std::string& name, unsigned index) const {
    return number(section, name, index, 16);
}
renderer::DisplayRegisters StateFile::display() const {
    const auto get = [&](const char* name) { return hex("gs_privileged", name); };
    return {get("pmode"), get("smode2"), get("dispfb1"), get("display1"), get("dispfb2"), get("display2")};
}

Recording::Recording(const std::filesystem::path& folder, renderer::Backend& backend)
    : memory_(read_file(folder / "ram.bin", 32 << 20)), scratchpad_(read_file(folder / "scratchpad.bin", 16 << 10)),
      packets_(backend), vu1_(read_file(folder / "vu1_code.bin", 16 << 10), list_.vu1_data(), packets_) {
    const StateFile state(folder);
    const auto u32 = [&](const char* section, const char* name, unsigned index = 0) {
        return static_cast<std::uint32_t>(state.decimal(section, name, index));
    };
    const auto u16 = [&](const char* name) { return static_cast<std::uint16_t>(u32("vif1", name)); };
    channel_ = u32("dma", "channel");
    kick_ = {u32("dma", "chcr"), u32("dma", "madr"), u32("dma", "qwc"), u32("dma", "tadr"), u32("dma", "asr0"),
             u32("dma", "asr1")};

    std::ranges::copy(read_file(folder / "vu1_data.bin", 16 << 10), list_.vu1_data().begin());
    auto& vif = list_.vif;
    vif.cycle_length = static_cast<std::uint8_t>(u16("cycle"));
    vif.write_length = static_cast<std::uint8_t>(u16("cycle") >> 8);
    vif.mode = static_cast<std::uint8_t>(u16("mode"));
    vif.mask = u32("vif1", "mask");
    vif.base = u16("base"), vif.offset = u16("ofst"), vif.top = u16("top"), vif.next_top = u16("tops");
    vif.itop = u16("itop"), vif.next_itop = u16("itops"), vif.mark = u16("mark");
    vif.second_buffer = u32("vif1", "stat") & 0x80;
    for (unsigned i = 0; i < 4; ++i) vif.row[i] = u32("vif1", "row", i), vif.column[i] = u32("vif1", "col", i);

    renderer::Registers registers{};
    for (unsigned i = 0; i < registers.size(); ++i) {
        constexpr auto digits = "0123456789abcdef";
        registers[i] = state.hex("gs", {digits[i >> 4], digits[i & 15]});
    }
    packets_.restore(registers);

    std::array<std::array<std::uint32_t, 4>, 32> vector_registers;
    for (unsigned i = 0; i < 128; ++i)
        vector_registers[i / 4][i % 4] = static_cast<std::uint32_t>(state.hex("vu1", "vf", i));
    vu1_.restore(vector_registers);
}

std::vector<std::uint32_t> Recording::run() {
    if (channel_ != 1) throw std::runtime_error("not a start of DMA channel 1");
    return run(kick_);
}

std::vector<std::filesystem::path> list_folders(const std::filesystem::path& field) {
    std::vector<std::filesystem::path> lists;
    for (;;) {
        auto folder = field / ("kick" + std::to_string(lists.size()));
        if (!std::filesystem::exists(folder)) break;
        lists.push_back(std::move(folder));
    }
    if (lists.empty()) throw std::runtime_error("no recorded list in " + field.string());
    return lists;
}
