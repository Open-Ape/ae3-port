#pragma once

#include <memory>

namespace ae3 {
class Jumps;

class Distance {
public:
    Distance();
    ~Distance();
    void start(Jumps &jumps);
    void stop();
    [[nodiscard]] bool active() const { return parts_ != nullptr; }

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};
} // namespace ae3
