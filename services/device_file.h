// A whole file by its name with a device in front, like "cdrom0:\\MODULES\\FILE3.IRX;1". For the few functions of the system
// that take a name; the game itself reads its files through FILE3.
#pragma once

#include "drive.h"

#include <functional>
#include <optional>
#include <string>

namespace services {

// Waits until the drive is free. Calls `then` with the file's content when the drive has read it, or with nothing if there is no such file or device.
void read_device_file(Board& board, Drive& drive, const std::string& name, std::function<void(std::optional<Bytes>)> then);

} // namespace services
