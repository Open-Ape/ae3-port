// Where the comparisons put their own drive below CDVDMAN and CDVDFSV: places in the two original modules. The
// Japanese disc has both in an earlier edition (IOPRP300.IMG, SDK 3.0.0) than the other two.
#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

struct CdvdPlaces {
    std::uint32_t manager_size; // of the file CDVDMAN, by which the edition is known
    std::uint32_t version;      // what both modules say when they are asked at the start
    // CDVDFSV
    std::uint32_t address_of_state, import_of_read, import_of_wait;
    // CDVDMAN
    std::uint32_t state, media, callback, two_layers, layers_known, search_reads, search_waits;
};

inline constexpr CdvdPlaces cdvd_editions[]{
    {85053, 0x226, 0x5768, 0x4D90, 0x4CC8, 0x1AFD0, 0xDBFC, 0xDCC0, 0x44A0, 0x1B05D, 0x801C, 0x94B8}, // American, European
    {83053, 0x225, 0x5568, 0x4BB8, 0x4AF0, 0x1AB50, 0xD78C, 0xD840, 0x4458, 0x1ABDD, 0x7E14, 0x91A8}, // Japanese
};
inline const CdvdPlaces* cdvd_places = nullptr; // ps2xIOP makes its drive by itself, so this cannot be given to it

inline void find_cdvd_places(const std::string& folder) {
    const auto size = std::filesystem::file_size(folder + "/CDVDMAN");
    for (const CdvdPlaces& edition : cdvd_editions)
        if (edition.manager_size == size) cdvd_places = &edition;
    if (!cdvd_places) throw std::runtime_error("CDVDMAN of " + std::to_string(size) + " bytes is not known here");
}
