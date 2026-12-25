#pragma once

#include "controller.h"
#include "windows_things.h"

#include <map>
#include <memory>

namespace platform {

class Switch2Controllers {
public:
    explicit Switch2Controllers(Focused focused) : focused_(std::move(focused)) {}
    [[nodiscard]] std::vector<std::shared_ptr<Controller>> look(const std::vector<std::wstring>& paths);

private:
    Focused focused_;
    std::map<std::wstring, std::weak_ptr<Controller>> open_;
};

} // namespace platform
