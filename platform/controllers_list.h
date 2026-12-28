#pragma once

#include <span>
#include <string>

namespace platform {

struct Device;
[[nodiscard]] std::string controllers_json(std::span<const Device> devices);

// The launcher calls the program with --controllers json and closes its input to stop it.
int list_controllers();

} // namespace platform
