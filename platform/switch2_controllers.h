#pragma once

#include "controller.h"
#include "windows_things.h"

#include <map>
#include <memory>
#include <set>

namespace platform {

class Switch2Controllers {
public:
    explicit Switch2Controllers(Focused focused) : focused_(std::move(focused)) {}
    [[nodiscard]] std::vector<std::shared_ptr<Controller>> look(const std::vector<std::wstring>& paths);

private:
    Focused focused_;
    std::map<std::wstring, std::weak_ptr<Controller>> open_;
    std::set<std::wstring> failed_; // those that an earlier search has found, but could not start
};

} // namespace platform
