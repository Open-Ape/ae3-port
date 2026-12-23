#include "coverage.h"

#include "call.h"
#include "clock.h"
#include "loops.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <share.h>
#include <stdexcept>
#include <vector>

namespace ae3 {
namespace {

const GameMap *functions;
std::vector<Address> jumps; // where the jump of each function led, in the order of the map; 0: not watched, or called already
std::FILE *file;

// The game may only read and execute the page with the jump, so the usual one is written through the second view of the same memory.
void write_usual_jump(Address where, Address to)
{
    const std::uint32_t distance = to - (where + 5);
    std::uint8_t code[5] = {0xE9};
    std::memcpy(code + 1, &distance, 4);
    std::memcpy(at(std::uint64_t{where} + (ram_second.start - ram.start)), code, sizeof code);
}

void first_call(GameCall &call)
{
    crossings = crossings - 1; // nothing has left the game
    const auto index = static_cast<std::size_t>(functions->find(call.address()) - functions->functions.data());
    call.next = jumps[index];
    write_usual_jump(call.address(), jumps[index]);
    std::fprintf(file, "%llu %08X\n", static_cast<unsigned long long>(PictureClock::field_at(console_time.now())), call.address());
    std::fflush(file); // also for a run that is ended from outside
}

} // namespace

void watch_first_calls(const GameMap &map, const std::filesystem::path &to)
{
    functions = &map;
    file = _wfsopen(to.c_str(), L"wb", _SH_DENYWR);
    if (!file)
        throw std::runtime_error("Cannot write " + to.string() + ".");
    std::fprintf(file, "# ae3 coverage 1\n");
    for (const Function &f : map.functions) {
        std::int32_t distance;
        std::memcpy(&distance, at(f.address + 1), 4);
        const Address leads_to = f.address + 5 + static_cast<Address>(distance);
        const bool plain = *at(f.address) == 0xE9 && image_range.contains(leads_to); // the program answers for the others, or watches them for its log
        jumps.push_back(plain ? leads_to : 0);
        if (plain)
            write_watch(f.address, first_call);
        else
            std::fprintf(file, "answered %08X\n", f.address);
    }
    std::fflush(file);
}

void keep_watched_jumps_open(const GameMap &map)
{
    const Range pages = jump_pages(map);
    protect({pages.start + (ram_second.start - ram.start), pages.end + (ram_second.start - ram.start)}, Access::read_write);
}

} // namespace ae3
