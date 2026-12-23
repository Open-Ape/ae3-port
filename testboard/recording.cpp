#include "recording.h"

#include "image.h"
#include "json.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace board {
namespace {

using ae3::Json;
using ae3::parse_hex;

Quad quad(std::string_view digits) // 32 digits, the highest first
{
    return {parse_hex(digits.substr(16)), parse_hex(digits.substr(0, 16))};
}

std::uint32_t word(const Json &json) { return static_cast<std::uint32_t>(json.number()); }

template <class T, std::size_t N, class F> void fill(T (&to)[N], const Json &from, F convert)
{
    if (from.items().size() != N)
        throw std::runtime_error("a list of registers has the wrong length");
    for (std::size_t i = 0; i < N; i++)
        to[i] = convert(from.items()[i]);
}

Registers registers(const Json &json)
{
    Registers r;
    auto as_quad = [](const Json &j) { return quad(j.text()); };
    fill(r.general, json["gpr"], as_quad);
    fill(r.real, json["fpr"], word);
    fill(r.vector, json["vf"], as_quad);
    fill(r.integer, json["vi"], word);
    r.accumulator = quad(json["acc"].text());
    r.random = quad(json["r"].text());
    r.quotient = word(json["q"]);
    r.clip = word(json["clip"]);
    r.shift = word(json["sa"]);
    r.fpu_accumulator = word(json["facc"]);
    r.lo[0] = json["lo"].hex();
    r.lo[1] = json["lo1"].hex();
    r.hi[0] = json["hi"].hex();
    r.hi[1] = json["hi1"].hex();
    return r;
}

std::vector<Change> changes(const Json &json)
{
    std::vector<Change> result;
    for (const Json &item : json.items()) {
        Change c;
        c.start = word(item.items().at(0));
        const std::string_view digits = item.items().at(1).text();
        c.bytes.resize(digits.size() / 2);
        for (std::size_t i = 0; i < c.bytes.size(); i++)
            c.bytes[i] = static_cast<std::uint8_t>(parse_hex(digits.substr(i * 2, 2)));
        result.push_back(std::move(c));
    }
    return result;
}

} // namespace

std::array<std::uint64_t, 2> page_hash(const std::uint8_t *page)
{
    std::uint64_t first = 0x9E3779B97F4A7C15, second = 0xC2B2AE3D27D4EB4F;
    for (int i = 0; i < 4096; i += 8) {
        std::uint64_t word;
        std::memcpy(&word, page + i, 8);
        first = std::rotl(first ^ word * 0x87C37B91114253D5, 31) * 0x4CF5AD432745937F;
        second = std::rotl(second + (word ^ 0x52DCE729DA3ED7B5), 27) * 0xFF51AFD7ED558CCD + first;
    }
    const auto mix = [](std::uint64_t k) {
        k = (k ^ k >> 33) * 0xFF51AFD7ED558CCD;
        k = (k ^ k >> 33) * 0xC4CEB9FE1A85EC53;
        return k ^ k >> 33;
    };
    first = mix(first + second);
    second = mix(second + first);
    return {first, second};
}

Store::Store(const std::filesystem::path &folder) : folder_(folder)
{
    const std::string index = ae3::read_file(folder / "pages.idx");
    std::string_view rest = index;
    index_.reserve(index.size() / 40);
    while (!rest.empty()) {
        std::string_view line = rest.substr(0, rest.find('\n'));
        rest.remove_prefix(std::min(rest.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (line.size() < 34)
            continue;
        index_[{parse_hex(line.substr(0, 16)), parse_hex(line.substr(16, 16))}] =
            {static_cast<std::uint32_t>(parse_hex(line.substr(33)) / 4096)};
    }
    HANDLE file = CreateFileW((folder / "pages.bin").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER size{};
    if (file != INVALID_HANDLE_VALUE && GetFileSizeEx(file, &size) && size.QuadPart) {
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        blocks_ = mapping ? static_cast<const std::uint8_t *>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0)) : nullptr;
        block_count_ = static_cast<std::uint32_t>(size.QuadPart / 4096);
        if (mapping)
            CloseHandle(mapping);
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    if (!blocks_)
        throw std::runtime_error("Cannot open " + (folder / "pages.bin").string() + ".");
}

Store::~Store() { UnmapViewOfFile(blocks_); }

std::uint32_t Store::find(const Hash &hash) const
{
    auto found = index_.find(hash);
    if (found == index_.end() || found->second.block >= block_count_)
        throw std::runtime_error("the recording names a memory page that is not in the store");
    if (!found->second.checked && page_hash(block(found->second.block)) != hash)
        throw std::runtime_error("a memory page in the store is broken");
    found->second.checked = true;
    return found->second.block;
}

std::vector<std::string> Store::names() const
{
    std::vector<std::string> result;
    for (const auto &entry : std::filesystem::directory_iterator(folder_ / "captures"))
        if (entry.path().extension() == ".json")
            result.push_back(entry.path().filename().string());
    std::sort(result.begin(), result.end());
    return result;
}

Recording Store::read(const std::string &name) const
{
    const std::string text = ae3::read_file(folder_ / "captures" / name);
    const Json json = Json::read(text);
    if (json["format"].text() != "2")
        throw std::runtime_error("a recording of another format");
    Recording r;
    r.function = word(json["fn"]);
    r.end = word(json["end"]);
    r.stack = word(json["sp0"]);
    r.before = registers(json["entry"]);
    r.after = registers(json["final"]);
    r.changes = changes(json["final_delta"]);
    auto hash = [](std::string_view digits) { return Hash{parse_hex(digits.substr(0, 16)), parse_hex(digits.substr(16))}; };
    for (const Json &item : json["pagelist"].items()) { // a block that holds the hashes of 256 pages
        const std::uint8_t *list = block(find(hash(item.text())));
        for (int i = 0; i < 256; i++) {
            Hash h;
            std::memcpy(h.data(), list + i * 16, 16);
            r.pages.push_back(find({_byteswap_uint64(h[0]), _byteswap_uint64(h[1])}));
        }
    }
    if (r.pages.size() != ae3::ram.end / 4096 || json["spr"].items().size() != 4)
        throw std::runtime_error("a recording without the whole memory");
    for (std::size_t i = 0; i < 4; i++)
        r.scratch[i] = find(hash(json["spr"].items()[i].text()));
    for (const Json &item : json["events"].items()) {
        Call c;
        c.source = word(item["source"]);
        c.target = word(item["target"]);
        c.before = registers(item["at"]);
        c.after = registers(item["ret"]);
        c.stack = static_cast<Address>(c.before.general[29].low);
        c.changes = changes(item["delta"]);
        r.calls.push_back(std::move(c));
    }
    return r;
}

} // namespace board
