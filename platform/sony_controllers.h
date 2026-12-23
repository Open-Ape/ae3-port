// DualSense and DualShock 4, spoken to directly. Windows itself gives them neither rumble nor their triggers' way in a form
// that is the same by cable and by radio.
#pragma once

#include "controller.h"
#include "windows_things.h"

#include <map>
#include <memory>

namespace platform {

class SonyControllers {
public:
    explicit SonyControllers(Focused focused) : focused_(std::move(focused)) {}

    // Those that were not there the last time. Opening one can take a while, by radio up to seconds: not for the game's thread.
    [[nodiscard]] std::vector<std::shared_ptr<Controller>> look(const std::vector<std::wstring>& paths);
    [[nodiscard]] static bool knows(unsigned vendor, unsigned product);

private:
    Focused focused_;
    std::map<std::wstring, std::weak_ptr<Controller>> open_;
};

// The number behind "vid" or "pid" in a path of Windows, which writes vid_054c by cable and vid&0002054c by radio. 0: none.
[[nodiscard]] unsigned number_in_path(const std::wstring& path, const wchar_t* which);

} // namespace platform
