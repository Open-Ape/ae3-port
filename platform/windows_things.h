// Small helpers around Windows that several files need.
#pragma once

#include <windows.h>

#include <functional>
#include <string>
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

} // namespace platform
