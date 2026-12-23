#include "version.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace ae3 {

const std::string version = AE3_VERSION;
const std::string source = "https://github.com/Open-Ape/ae3-port/tree/v" + version;

std::string build_number()
{
    const auto *program = reinterpret_cast<const char *>(GetModuleHandleW(nullptr));
    const auto *head = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(program + reinterpret_cast<const IMAGE_DOS_HEADER *>(program)->e_lfanew);
    const IMAGE_DATA_DIRECTORY &place = head->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    const auto *entries = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY *>(program + place.VirtualAddress);
    for (std::size_t i = 0; i < place.Size / sizeof *entries; i++) {
        struct {
            char kind[4];
            GUID number;
        } symbols;
        if (entries[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || entries[i].SizeOfData < sizeof symbols)
            continue;
        std::memcpy(&symbols, program + entries[i].AddressOfRawData, sizeof symbols);
        char text[20];
        std::snprintf(text, sizeof text, "%08lX%04X%04X", symbols.number.Data1, symbols.number.Data2, symbols.number.Data3);
        return text;
    }
    return "unknown";
}

std::string about_this_program()
{
    return "ae3-port " + version + ", build " + build_number() + ". Unofficial PC port of Ape Escape 3, free software (GPL-3.0). Source: " + source;
}

} // namespace ae3
