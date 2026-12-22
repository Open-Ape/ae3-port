#include "openape/asset.hpp"
#include "openape/vfi.hpp"

// The offline reader bounds the buffers and translates guest pointers. No
// guest addresses or register layout enter the host library.
using Byte = std::uint8_t;
using Word = std::uint32_t;

extern "C" Word replay_vfi_crc(const char* path) noexcept {
    return openape::vfi_crc16(path);
}

extern "C" int replay_vfi_header(const Byte* bytes, Word* fields) noexcept {
    const auto header = openape::vfi_header({bytes, 16});
    if (!header) return -1;
    fields[0] = header->index_sectors;
    fields[1] = header->word_0c;
    return 0;
}

// Null path selects the by-offset call. A miss (-1) differs from an unusable
// index (-2) so a corrupt fixture cannot masquerade as a successful miss.
extern "C" int replay_vfi_file(const Byte* bytes, Word size, const char* path,
                               Word offset, Word* fields) noexcept try {
    const auto index = openape::VfiIndex::parse({bytes, size});
    if (!index) return -2;
    const auto file = path ? index->find(path) : index->at(offset);
    if (!file) return -1;
    fields[0] = file->sector;
    fields[1] = file->size;
    return static_cast<int>(file->record_offset);
} catch (...) {
    return -2;
}

extern "C" Word replay_asset_size(const Byte* bytes) noexcept {
    return *openape::asset_size({bytes, 4});
}

extern "C" int replay_inflate_asset(const Byte* stored, Word length,
                                    Byte* output, Word capacity) noexcept {
    return openape::inflate_asset({stored, length}, {output, capacity});
}

extern "C" int replay_expand_sz(Byte* buffer, Word capacity, Word length) noexcept try {
    return openape::expand_sz({buffer, capacity}, length);
} catch (...) {
    return -1;
}
