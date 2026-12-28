// Small helpers around Windows that several files need.
#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace platform {

class Handle { // closes itself
public:
    Handle() = default;
    explicit Handle(HANDLE h) : handle_(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    ~Handle() {
        if (handle_) CloseHandle(handle_);
    }
    [[nodiscard]] HANDLE get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HANDLE handle_ = nullptr;
};

[[nodiscard]] inline Handle make_event(bool manual) { return Handle(CreateEventW(nullptr, manual, FALSE, nullptr)); }

using Focused = std::function<bool()>;
[[nodiscard]] bool program_has_focus(); // the window in front belongs to this program

[[nodiscard]] std::vector<std::wstring> interface_paths(GUID kind);
[[nodiscard]] std::vector<std::wstring> hid_paths(); // all devices of this kind that are plugged in now, in small letters
[[nodiscard]] std::optional<DWORD> device_node(const std::wstring& path); // the device in Windows' tree that offers this

// Whether a program makes this device up. ViGEm (which DS4Windows uses), Parsec and others like them bring a bus of their own, and nothing stands above it
// but the root of the tree. Above everything that is plugged in stands the computer's own hardware. False if Windows does not tell.
[[nodiscard]] bool made_up(const std::wstring& path);
[[nodiscard]] bool software_bus(std::wstring_view highest); // the name of the device directly below the root, like ROOT\SYSTEM\0002

} // namespace platform
