#include "patches.h"

#include "call.h"
#include "log.h"

#include <algorithm>
#include <fstream>
#include <string>

namespace ae3 {
namespace {

// All pieces of the image with this name lead to another place from now on.
void replace(const GameMap &map, const std::string &name, Address to)
{
    for (const GameMap::Symbol &s : map.symbols)
        if (s.name == name && s.size >= 5) {
            const Range pages{s.start & ~0xFFFu, (s.start + 5 + 0xFFF) & ~0xFFFu};
            protect(pages, Access::read_write);
            write_jump(s.start, to);
            protect(pages, Access::execute);
        }
}

} // namespace

bool patch(GameMap &map, const std::filesystem::path &folder)
{
    std::string release = "SCUS_975.01";
    if (std::ifstream named(folder / "release.txt"); named)
        named >> release;
    if (release != map.places.release) {
        const std::u8string where = folder.u8string();
        tell("The patches in %s belong to the release %s of the game, and %s runs. So they are left out", std::string(where.begin(), where.end()).c_str(), release.c_str(),
             map.places.release.c_str());
        return false;
    }
    if (std::filesystem::exists(folder / "patches.elf")) {
        GameMap more;
        load_image(folder / "patches.elf", more);
        for (const GameMap::Symbol &s : more.symbols) {
            if (s.name.starts_with("ee_asm_"))
                replace(map, s.name, s.start);
            if (!s.name.starts_with("f_"))
                continue;
            const auto address = static_cast<Address>(std::stoul(s.name.substr(2), nullptr, 16));
            std::erase_if(map.functions, [&](const Function &f) { return f.address == address; });
            Function f;
            f.address = address;
            f.at = s.start;
            f.size = s.size;
            f.name = s.name;
            f.source = "patches";
            map.functions.push_back(f);
            tell("Patched: %s", s.name.c_str());
        }
        map.sort();
        map.symbols.insert(map.symbols.end(), more.symbols.begin(), more.symbols.end());
        std::sort(map.symbols.begin(), map.symbols.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    }
    std::ifstream in(folder / "names.txt");
    std::string name;
    Address address;
    while (in >> name >> std::hex >> address)
        replace(map, name, address);
    return true;
}

} // namespace ae3
