#include "controller.h"

#include <chrono>
#include <utility>

namespace platform {

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string device_token(std::wstring_view path) {
    // FNV-1a on the code units. Unlike std::hash, the result has to survive a change of compiler.
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto c : path) hash = (hash ^ static_cast<std::uint32_t>(c)) * 1099511628211ull;
    return std::to_string(hash);
}

Controller::Controller(std::string label, std::string kind, std::string link, std::string token)
    : name(std::move(label)), model(std::move(kind)), connection(std::move(link)), id(model + ":" + token) {}

void Controller::publish(const Reading& reading, double when) {
    const std::lock_guard hold(lock_);
    const auto fresh = reading.now.buttons & ~latest_.reading.now.buttons & ~std::uint32_t{button::l2 | button::r2};
    // What is held already when a controller comes is no press.
    if (fresh && !latest_.silent) {
        latest_.press = fresh;
        latest_.pressed = when;
        auto& faces = latest_.faces;
        if (fresh & button::cross) faces.cross = {when, faces.cross.sequence + 1};
        if (fresh & button::circle) faces.circle = {when, faces.circle.sequence + 1};
        if (fresh & button::left) faces.left = {when, faces.left.sequence + 1};
    }
    latest_.reading = reading;
    latest_.silent = false;
}

void Controller::fall_silent() {
    const std::lock_guard hold(lock_);
    latest_.reading = {}; // whatever was pressed at the end is not held for ever
    latest_.silent = true;
}

void Controller::order(Force force) {
    const std::lock_guard hold(lock_);
    motors_.order(force, seconds());
}

void Controller::leave() {
    fall_silent();
    gone_.store(true, std::memory_order_release);
}

std::optional<Force> Controller::force_due(bool focused) {
    const std::lock_guard hold(lock_);
    return motors_.due(seconds(), focused);
}

bool Controller::motors_busy() const {
    const std::lock_guard hold(lock_);
    return motors_.busy();
}

} // namespace platform
