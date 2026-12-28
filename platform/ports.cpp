#include "ports.h"
#include "settings.h"

#include <algorithm>

namespace platform {
namespace {

using Choices = std::array<std::string_view, 2>;
using Places = std::array<Source*, 2>;

// A Sony controller that is charged by cable can still play by radio. Both connections tell its address, so both have the same ID.
bool two_ways(const Source& a, const Source& b) {
    return a.there && b.there && a.controller->id == b.controller->id && a.controller->connection != b.controller->connection;
}

// The connection in use stays, unless it falls silent while the other one speaks.
void join_connections(std::span<Source> sources) {
    for (auto& source : sources) {
        const auto other = std::ranges::find_if(sources, [&](const Source& s) { return two_ways(s, source); });
        if (other == sources.end()) source.spare = false;
        else if (&source < &*other) { // the one that came first decides for both
            if (source.latest.silent != other->latest.silent) source.spare = source.latest.silent;
            other->spare = !source.spare;
        }
    }
}

// Whether somebody wants to play with it. Steam and DS4Windows show a controller a second time as another one, and nothing tells for sure which one it copies.
// It could also belong to a friend who plays from far away. So such two are never joined, and nobody loses a place because of them. But a free place is
// only for a press of its own: none that the other one of the two has made at the same time.
bool wants_to_play(const Source& source, std::span<const Source> sources, double now) {
    const bool made_up = source.controller->made_up();
    const auto could_be_the_same = [&](const Source& other) {
        return other.there && other.controller->made_up() != made_up && (made_up || other.player); // a real one only gives way to a copy that plays already
    };
    if (std::ranges::none_of(sources, could_be_the_same)) return in_use(source.mapped);
    constexpr double before = 0.1, after = 0.05, too_old = 0.25; // seconds. A copy comes some reports later than what it copies
    const auto& latest = source.latest;
    const double age = now - latest.pressed;
    return latest.press & 0xffff && age >= after && age < too_old && std::ranges::none_of(sources, [&](const Source& other) {
        return could_be_the_same(other) && other.latest.pressed > latest.pressed - before;
    });
}

Places choose(std::span<Source> sources, const Choices& choices, bool awake, double now) {
    Places places{};
    const auto without_place = [&](const Source& s) { return s.there && !s.spare && std::ranges::find(places, &s) == places.end(); };
    // A fixed choice has its place even untouched. While it is away, its place works like an automatic one.
    for (unsigned p = 0; p < places.size(); ++p)
        for (auto& source : sources)
            if (!places[p] && source.controller->id == choices[p] && without_place(source)) places[p] = &source;
    const auto give = [&](unsigned p, Source& source) {
        if (places[p] || choices[p] == "none") return false;
        places[p] = &source;
        return true;
    };
    for (auto& source : sources) // whoever has a place keeps it
        if (source.player && without_place(source)) give(source.player - 1, source);
    for (auto& source : sources)
        if (awake && without_place(source) && wants_to_play(source, sources, now) && !give(0, source)) give(1, source);
    return places;
}

} // namespace

std::array<std::optional<Controls>, 2> assign_players(std::span<Source> sources, const Settings& settings, bool awake, double now) {
    for (auto& source : sources) {
        const auto& controller = *source.controller;
        source.there = !controller.gone();
        source.latest = controller.latest();
        source.mapped = source.latest.reading.controls(usable(settings.layout_for(controller.model), controller.model), settings);
    }
    join_connections(sources);
    const auto places = choose(sources, {settings.player1, settings.player2}, awake, now);
    for (auto& source : sources) {
        // A spare connection has the same place, so that the game goes on in the same moment when somebody pulls out the cable.
        const auto place = std::ranges::find_if(places, [&](const Source* s) { return s && (s == &source || two_ways(*s, source)); });
        const auto player = place == places.end() ? 0u : static_cast<unsigned>(place - places.begin()) + 1;
        if (source.player && player != source.player) source.controller->order({});
        source.player = player;
    }
    std::array<std::optional<Controls>, 2> result{};
    for (unsigned p = 0; p < places.size(); ++p)
        if (places[p]) result[p] = awake ? respond(places[p]->mapped, settings) : Controls{};
    return result;
}

} // namespace platform
