#include "controller.h"

#include <chrono>
#include <utility>

namespace platform {

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Controller::Controller(std::string name, std::string serial) : name_(std::move(name)), serial_(std::move(serial)) {
    static std::atomic<std::uint32_t> last{0};
    id_ = ++last;
}

void Controller::order(Force force) {
    const std::lock_guard hold(lock_);
    motors_.order(force, seconds());
}

void Controller::leave() {
    publish({}); // whatever was pressed at the end is not held for ever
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
