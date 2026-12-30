#pragma once
// Resolve Select, Back and F1's Left confirmation. The game uses raw input.
#include "platform/controller.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace ae3 {

class FacePress {
public:
    static constexpr auto buttons = platform::button::cross | platform::button::circle;

    bool waiting() const { return std::ranges::any_of(presses_, &Press::pending); }
    bool left_pressed() const { return left_; }

    void reset(std::uint32_t held)
    {
        // A target change cancels the action, not an outstanding second report.
        for (auto& press : presses_) {
            // Only the source that pressed Back or Select must release it.
            if (press.pending && press.first.kind == Kind::pro && (held & press.first.face)) {
                const auto at = sources_.find(press.first.id);
                if (at != sources_.end()) at->second.canceled = true;
            }
            press.pending = false;
        }
        if (sources_.empty()) blocked_ = (held & buttons) != 0;
    }

    void open(std::uint32_t held)
    {
        // The menu did not observe releases during gameplay.
        sources_.clear();
        held_ = 0;
        reset(held);
    }

    void begin(double now)
    {
        now_ = now;
        left_ = false;
        edges_.clear();
        for (auto& [id, source] : sources_) source.seen = false;
        std::erase_if(presses_, [](const Press& p) { return !p.pending && p.paired; });
        for (auto& press : presses_) press.fresh = false;
    }

    // Each input has its own release. A late held copy cannot hide a new physical tap.
    void see(const std::string& id, const std::string& model, bool steam, std::uint32_t held, const platform::FaceHistory& faces)
    {
        const auto kind = steam ? Kind::steam : model == "switch2" ? Kind::pro :
                          model == "dualsense" || model == "dualshock4" ? Kind::sony : Kind::other;
        const auto [at, added] = sources_.try_emplace(id);
        auto& source = at->second;
        const bool known = !added && source.kind == kind && source.model == model;
        const auto face = held & buttons;
        if (!known) reset(0);
        // Suppress a second device joining the same held position. A source that
        // already participated can release and tap again while its copy lingers.
        const auto joined = known ? source.joined & group(held_) : 0u;
        bool canceled = known && source.canceled && (source.held & face);
        const auto observe = [&](std::uint32_t bit, const auto& down, const auto& before) {
            const bool advanced = down.sequence && (!known || down.sequence > before.sequence);
            if (held & bit) {
                // A new down proves there was a release, even between two held samples.
                if (!known || !(source.held & bit) || advanced) {
                    if (bit & buttons) canceled = false;
                    const auto when = down.when == platform::FaceHistory::Down{}.when ? now_ : down.when;
                    edges_.push_back({id, kind, bit, when, known, !(joined & bit) && (held_ & bit), false});
                }
            } else if (advanced && (bit & buttons) &&
                       (kind == Kind::pro || (kind == Kind::sony && !known && down.when + window >= now_))) {
                // Even on a neutral first sample, a recorded tap can veto a copy
                // by report time. It must never issue a command of its own.
                edges_.push_back({id, kind, bit, down.when, true, false, true});
            }
        };
        observe(platform::button::cross, faces.cross, source.faces.cross);
        observe(platform::button::circle, faces.circle, source.faces.circle);
        observe(platform::button::left, faces.left, source.faces.left);
        if (face == buttons || (!known && face)) blocked_ = true;
        source = {model, kind, held, faces, joined | group(held), true, canceled};
    }

    std::uint32_t take(std::string* live = nullptr)
    {
        if (std::erase_if(sources_, [](const auto& entry) { return !entry.second.seen; })) reset(0);
        const std::string* pro = nullptr;
        const std::string* steam = nullptr;
        bool several = false, canceled_pro = false;
        held_ = 0;
        for (const auto& [id, source] : sources_) {
            held_ |= source.held;
            canceled_pro |= source.canceled;
            if (source.kind != Kind::pro && source.kind != Kind::steam) continue;
            auto& slot = source.kind == Kind::steam ? steam : pro;
            if (slot) several = true;
            slot = &id;
        }

        // Match in edge order. The oldest outstanding press can still need its
        // copy after the same source has released and begun a second press.
        for (const auto& edge : edges_) {
            if (edge.kind != Kind::other && pair(edge, several)) continue;
            if (edge.duplicate) continue;
            const bool left = edge.face == platform::button::left;
            // A canceled native hold can outlast the timed pairing record.
            if (!left && edge.kind == Kind::steam && canceled_pro) continue;
            const auto other = std::ranges::find_if(presses_, [&](const Press& p) {
                return !left && !edge.missed && p.pending && p.first.id != edge.id;
            });
            if (other != presses_.end()) {
                if (other->first.face != edge.face) blocked_ = true;
                continue;
            }
            // Left acts immediately. Keep its down only to consume the other report.
            if (left && edge.known) left_ = true;
            const auto* peer = left ? nullptr : edge.kind == Kind::steam ? pro : edge.kind == Kind::pro ? steam : nullptr;
            // An empty expected ID also covers a translated slot that has not reported yet.
            presses_.push_back({.first = edge, .expected = peer && !several ? *peer : "", .until = std::max(now_, edge.when) + window,
                                .pending = !left && !blocked_ && !edge.missed, .paired = edge.kind == Kind::other,
                                .await_peer = peer && (edge.kind == Kind::steam || several)});
        }
        // The previous sample could have stalled after reading a release.
        // Check this sample's timestamps before retiring its outstanding copies.
        std::erase_if(presses_, [&](const Press& p) { return !p.pending && last_sample_ > p.until; });
        last_sample_ = now_;
        if (blocked_) {
            reset(0);
            blocked_ = (held_ & buttons) != 0;
            return 0;
        }
        for (auto& press : presses_) {
            if (!press.pending) continue;
            if (press.fresh && sources_.size() > 1) return 0;
            if (press.await_peer && !press.paired && now_ < press.until) return 0;
            press.pending = false;
            if (live) *live = press.first.id;
            return press.first.face;
        }
        return 0;
    }

private:
    // Steam can swap the two face buttons. Left is independent of either.
    static std::uint32_t group(std::uint32_t held)
    {
        return (held & platform::button::left) | ((held & buttons) ? buttons : 0u);
    }

    enum class Kind { other, sony, pro, steam };
    struct Source {
        std::string model;
        Kind kind = Kind::other;
        std::uint32_t held = 0;
        platform::FaceHistory faces{};
        std::uint32_t joined = 0;
        bool seen = false, canceled = false;
    };
    struct Edge {
        std::string id;
        Kind kind;
        std::uint32_t face;
        double when;
        bool known, duplicate, missed;
    };
    struct Press {
        Edge first;
        std::string expected;
        double until;
        bool pending, paired, fresh = true, await_peer;
    };

    bool pair(const Edge& edge, bool several)
    {
        for (auto& p : presses_) {
            if (p.paired || (p.first.kind == Kind::steam) == (edge.kind == Kind::steam)) continue;
            const auto& first = p.first;
            // A held connection has no first timestamp. Its copy can still be
            // stamped inside the observation window before a delayed UI poll.
            const bool timely = first.known && edge.known
                ? std::max(first.when, edge.when) <= std::min(first.when, edge.when) + window
                : now_ <= p.until || (edge.known && edge.when >= p.until - window && edge.when <= p.until);
            // Sony and D-pad copies have the same position. Consume one copy
            // across a release, without cutting short a possible Pro's wait.
            if (first.kind == Kind::sony || edge.kind == Kind::sony ||
                first.face == platform::button::left || edge.face == platform::button::left) {
                if (!timely || first.face != edge.face) continue;
                const auto source = sources_.find(first.id);
                if (source != sources_.end()) source->second.joined |= group(first.face);
                if (!p.await_peer) p.paired = true;
                return true;
            }
            if (!p.expected.empty() && p.expected != edge.id) continue;
            if (!timely) {
                if (!edge.missed && p.pending && first.face != edge.face) blocked_ = true;
                continue;
            }
            if (edge.missed) p.pending = false;
            // More than one possible peer: never guess which device Steam copied.
            // Keep waiting on agreement, and require release on disagreement.
            if (several) {
                if (first.face != edge.face) blocked_ = p.paired = true;
                return true;
            }
            p.paired = true;
            if (edge.kind == Kind::pro) p.first = edge;
            return true;
        }
        return false;
    }

    static constexpr double window = .050;
    std::map<std::string, Source> sources_;
    std::vector<Edge> edges_;
    std::vector<Press> presses_;
    std::uint32_t held_ = 0;
    double now_ = 0, last_sample_ = 0;
    bool blocked_ = false, left_ = false;
};

} // namespace ae3
