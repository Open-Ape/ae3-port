#include "check.hpp"
#include "openape/vfi.hpp"

#include <algorithm>
#include <array>

namespace {
using Bytes = std::array<std::uint8_t, 100>;

void half(Bytes& b, unsigned pos, unsigned value) {
    b[pos] = static_cast<std::uint8_t>(value);
    b[pos + 1] = static_cast<std::uint8_t>(value >> 8);
}

// Two top-level directories with the same basename and an actual CRC collision.
Bytes fixture() {
    Bytes b{'V','F','I',0, 1,0,0,0, 1,0,0,0, 42};
    half(b, 16, 2);
    half(b, 18, 2);
    half(b, 20, 40);
    half(b, 24, 72);
    half(b, 28, 100);
    for (unsigned i = 0; i < 2; ++i) {
        half(b, 32 + i * 4, 0xa64d);
        half(b, 34 + i * 4, 4 * i);
        const auto f = 40 + i * 16, d = 72 + i * 14;
        half(b, f, 16);
        half(b, f + 2, 14 * i);
        half(b, f + 4, i + 1);
        half(b, f + 8, 23 + i);
        b[f + 12] = 'a';
        half(b, d, 14);
        half(b, d + 2, 14);
        std::copy_n(i ? "4002" : "1778", 4, b.begin() + d + 8);
    }
    return b;
}
} // namespace

int main() {
    using namespace openape;
    CHECK(vfi_crc16("123456789") == 0x6f91);
    CHECK(vfi_crc16("1778/a") == 0xa64d);
    CHECK(vfi_crc16("4002///a") == 0xa64d);
    CHECK(vfi_crc16("/4002/a") != 0xa64d);

    auto bytes = fixture();
    CHECK(!vfi_header(std::span{bytes}.first(15)));
    auto header = vfi_header(bytes);
    CHECK(header && header->index_sectors == 1 && header->word_0c == 42);
    auto index = VfiIndex::parse(bytes, 4096 + 24);
    CHECK(index && index->size() == 2);
    CHECK(!VfiIndex::parse(bytes, 4096 + 23));
    auto first = index->find("1778/a"), second = index->find("///4002//a");
    CHECK(first && first->record_offset == 0 && first->byte_offset() == 2048 && first->size == 23);
    CHECK(second && second->record_offset == 16 && second->sector == 2 && second->size == 24);
    CHECK(index->at(16).value().sector == 2 && !index->at(1) && !index->at(0xffffffffu));
    CHECK(!index->find("") && !index->find("///") && !index->find("1778/a/"));
    CHECK(!index->find("4002/A") && !index->find("4002/b") && !index->find("a"));
    CHECK(!index->find(std::string_view("1778/a\0extra", 12)));

    // Make the second folder a child of the first (parent offset zero).
    half(bytes, 74, 28);
    std::copy_n("bin", 4, bytes.begin() + 80);
    std::copy_n("dir", 4, bytes.begin() + 94);
    half(bytes, 32, 0x2ac7);
    half(bytes, 34, 4);
    half(bytes, 36, 0xad56);
    half(bytes, 38, 0);
    bytes[52] = 'x';
    auto nested = VfiIndex::parse(bytes);
    CHECK(nested && nested->find("/bin//dir/a").value().record_offset == 16);
    CHECK(nested->find("bin/x").value().record_offset == 0 && !nested->find("dir/a"));
    CHECK(index->find("1778/a")); // Index owns its metadata.

    bytes = fixture();
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK(!VfiIndex::parse(std::span{bytes}.first(n)));
    for (auto [pos, value] : std::initializer_list<std::pair<unsigned, unsigned>>{
             {0, 0}, {4, 2}, {8, 0}, {16, 3}, {18, 1}, {20, 36}, {24, 38}, {28, 101},
             {32, 0xffff}, {34, 1}, {38, 0}, {40, 0}, {42, 1}, {44, 0}, {52, 0}, {72, 7},
             {74, 15}, {76, 14}, {86, 20}, {90, 14}}) {
        auto corrupt = bytes;
        half(corrupt, pos, value);
        CHECK(!VfiIndex::parse(corrupt));
    }
    std::fill_n(bytes.begin() + 52, 4, 'x');
    CHECK(!VfiIndex::parse(bytes));
}
