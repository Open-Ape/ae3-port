#include "coverage.h"

#include "clock.h"
#include "loops.h"

#include <windows.h>

#include <cstdio>
#include <share.h>
#include <stdexcept>

namespace ae3 {
namespace {

Jumps *jumps;
std::FILE *file;

void first_call(GameCall &call)
{
    crossings = crossings - 1; // nothing has left the game
    call.next = jumps->go_on(call.address());
    jumps->stop_watching(call.address());
    std::fprintf(file, "%llu %08X\n", static_cast<unsigned long long>(PictureClock::field_at(console_time.now())), call.address());
    std::fflush(file); // also for a run that is ended from outside
}

} // namespace

void watch_first_calls(const GameMap &map, Jumps &all, const std::filesystem::path &to)
{
    jumps = &all;
    file = _wfsopen(to.c_str(), L"wb", _SH_DENYWR);
    if (!file)
        throw std::runtime_error("Cannot write " + to.string() + ".");
    std::fprintf(file, "# ae3 coverage 1\n");
    for (const Function &f : map.functions)
        if (all.is_free(f.address))
            all.watch(f.address, first_call);
        else // the program answers for it, or watches it for its log
            std::fprintf(file, "answered %08X\n", f.address);
    std::fflush(file);
}

} // namespace ae3
