#pragma once

#include "jumps.h"

#include <map>
#include <span>

namespace ae3 {

// The game has one entry for drawing posed shapes. Interpolation can
// start or stop when the window moves to another screen, while the
// distance option can change separately whenever the menu closes.
struct ShapeWatch {
    inline static thread_local Entry between = nullptr, distance = nullptr;

    // During list collection only. A native near draw may need the previous
    // full-detail upload if the game's previous draw used a different mesh.
    struct Upload {
        Address owner, mesh, shape, group, stream;
        auto operator<=>(const Upload &) const = default;
    };
    using Previous = std::map<Upload, std::span<const float>>;
    inline static thread_local const Previous *previous = nullptr;

    static void draw(GameCall &call)
    {
        if (between) between(call);
        if (distance) distance(call);
    }

    static bool available(const Jumps &jumps, Address here)
    {
        return between || distance || jumps.is_free(here);
    }

    static void set(Jumps &jumps, Address here, Entry &slot, Entry watch)
    {
        const bool installed = between || distance;
        slot = watch;
        if (!installed && watch) jumps.watch(here, draw);
        if (installed && !between && !distance) jumps.stop_watching(here);
    }
};

} // namespace ae3
