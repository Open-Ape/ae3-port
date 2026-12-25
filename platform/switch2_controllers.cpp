#include "switch2_controllers.h"

#include "switch2.h"

#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <initializer_list>
#include <winusb.h>

#include <algorithm>
#include <thread>

namespace platform {
namespace {

using Byte = std::uint8_t;

// The HID collection is below MI_00. WinUSB is MI_01. The parent of both interfaces
// identifies the same physical pad even when Windows lists two pads in different orders.
std::optional<DEVINST> parent(const std::wstring& path, unsigned levels) {
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    ULONG size = sizeof instance;
    DEVPROPTYPE type{};
    DEVINST node{};
    if (CM_Get_Device_Interface_PropertyW(path.c_str(), &DEVPKEY_Device_InstanceId, &type,
            reinterpret_cast<BYTE*>(instance), &size, 0) != CR_SUCCESS || type != DEVPROP_TYPE_STRING ||
        CM_Locate_DevNodeW(&node, instance, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return {};
    for (unsigned i = 0; i < levels; ++i)
        if (CM_Get_Parent(&node, node, 0) != CR_SUCCESS) return {};
    return node;
}

struct Setup {
    WINUSB_INTERFACE_HANDLE usb = nullptr;
    Byte in = 0, out = 0;

    ~Setup() {
        if (usb) WinUsb_Free(usb);
    }

    bool connect(HANDLE file) {
        USB_INTERFACE_DESCRIPTOR desc{};
        if (!WinUsb_Initialize(file, &usb) || !WinUsb_QueryInterfaceSettings(usb, 0, &desc) || desc.bInterfaceNumber != 1) return false;
        for (Byte i = 0; i < desc.bNumEndpoints; ++i) {
            WINUSB_PIPE_INFORMATION pipe{};
            if (!WinUsb_QueryPipe(usb, 0, i, &pipe) || pipe.PipeType != UsbdPipeTypeBulk) continue;
            ULONG timeout = 150;
            if (!WinUsb_SetPipePolicy(usb, pipe.PipeId, PIPE_TRANSFER_TIMEOUT, sizeof timeout, &timeout)) return false;
            (pipe.PipeId & 128 ? in : out) = pipe.PipeId;
        }
        return in && out;
    }

    std::array<Byte, 80> reply{};
    ULONG received = 0;

    bool command(Byte group, Byte operation, std::initializer_list<Byte> payload = {}) {
        std::array<Byte, 28> packet{group, 0x91, 0, operation, 0, static_cast<Byte>(payload.size())};
        if (payload.size() > packet.size() - 8) return false;
        std::ranges::copy(payload, packet.begin() + 8);
        const auto length = static_cast<ULONG>(8 + payload.size());
        ULONG sent = 0;
        if (!WinUsb_WritePipe(usb, out, packet.data(), length, &sent, nullptr) || sent != length) return false;
        received = 0;
        return WinUsb_ReadPipe(usb, in, reply.data(), static_cast<ULONG>(reply.size()), &received, nullptr) &&
               received >= 8 && reply[0] == group && reply[3] == operation;
    }

    void calibration(switch2::Calibration& stick, Byte factory, Byte user) {
        // Read-only flash command. A user calibration with the marker overrides the factory one.
        if (command(2, 1, {0, 0, 0, 0, factory, 0x30, 1, 0}) && received == 80)
            stick.load(std::span(reply).subspan(16 + 40, 9));
        if (command(2, 1, {0, 0, 0, 0, user, 0xc0, 0x1f, 0}) && received == 80 && reply[16] == 0xb2 && reply[17] == 0xa1)
            stick.load(std::span(reply).subspan(18, 9));
    }

    bool start(switch2::Sticks& sticks) {
        calibration(sticks.left, 0x80, 0x40);
        calibration(sticks.right, 0xc0, 0x80);
        // USB sequence documented by SDL. The roles of 07/01, 11/01 and 01/0c are unknown.
        return command(7, 1) && command(12, 2, {39, 0, 0, 0}) && command(17, 1) &&
               command(10, 8, {1, 255, 255, 255, 255, 255, 255, 255, 255, 53, 0, 70, 0, 0, 0, 0, 0, 0, 0, 0}) &&
               command(12, 4, {39, 0, 0, 0}) && command(1, 12) && command(1, 1) &&
               command(8, 2, {1, 0, 0, 0}) && command(3, 10, {5, 0, 0, 0}) &&
               command(3, 13, {1, 0, 255, 255, 255, 255, 255, 255});
    }
};

class Pro final : public Controller {
public:
    Pro(Handle hid, switch2::Sticks sticks, Focused focused)
        : Controller("Nintendo Switch 2 Pro Controller"), hid_(std::move(hid)), sticks_(sticks),
          focused_(std::move(focused)), worker_([this] { run(); }) {}

    ~Pro() override {
        SetEvent(stop_.get());
        worker_.join();
    }

private:
    void run() {
        std::array<Byte, 64> input{};
        const Handle ready = make_event(true), written = make_event(true);
        const HANDLE events[]{stop_.get(), ready.get()};
        unsigned sequence = 0;
        Force current{};
        double next = 0, last = seconds();
        auto send = [&] {
            auto packet = switch2::rumble(current, sequence++);
            OVERLAPPED write{};
            write.hEvent = written.get();
            if (!WriteFile(hid_.get(), packet.data(), static_cast<DWORD>(packet.size()), nullptr, &write) &&
                GetLastError() != ERROR_IO_PENDING) return;
            if (WaitForSingleObject(written.get(), 50) != WAIT_OBJECT_0) CancelIoEx(hid_.get(), &write);
            DWORD count = 0;
            // Always drain a cancelled transfer before the packet goes out of scope.
            GetOverlappedResult(hid_.get(), &write, &count, TRUE);
        };
        while (ready && written && WaitForSingleObject(stop_.get(), 0) == WAIT_TIMEOUT) {
            OVERLAPPED read{};
            read.hEvent = ready.get();
            if (!ReadFile(hid_.get(), input.data(), static_cast<DWORD>(input.size()), nullptr, &read) &&
                GetLastError() != ERROR_IO_PENDING) break;
            const auto result = WaitForMultipleObjects(2, events, FALSE, 500);
            DWORD count = 0;
            if (result != WAIT_OBJECT_0 + 1) {
                CancelIoEx(hid_.get(), &read);
                GetOverlappedResult(hid_.get(), &read, &count, TRUE);
                break;
            }
            if (!GetOverlappedResult(hid_.get(), &read, &count, FALSE)) break;
            const double now = seconds();
            if (auto state = switch2::read(std::span(input).first(count), sticks_)) {
                publish(*state);
                last = now;
            } else {
                if (now - last > 0.5) break;
                continue;
            }
            const auto change = force_due(focused_());
            if (change) current = *change;
            // Active waves need a refresh about every 12 ms. Stop immediately on a focus change.
            if (change || (current != Force{} && now >= next)) {
                send();
                next = now + 0.012;
            }
        }
        if (current != Force{}) {
            current = {};
            send();
        }
        leave();
    }

    Handle hid_, stop_ = make_event(true);
    switch2::Sticks sticks_;
    Focused focused_;
    std::thread worker_;
};

} // namespace

std::vector<std::shared_ptr<Controller>> Switch2Controllers::look(const std::vector<std::wstring>& paths) {
    std::vector<std::shared_ptr<Controller>> found;
    std::erase_if(open_, [](const auto& item) {
        auto pad = item.second.lock();
        return !pad || pad->gone();
    });
    for (const auto& path : paths) {
        if (path.find(L"vid_057e&pid_2069&mi_00") == path.npos || open_.contains(path)) continue;
        const auto device = parent(path, 2);
        if (!device) continue;
        // DeviceInterfaceGUID published by the controller's WinUSB function.
        constexpr GUID kind{0x6f13725e, 0xef0e, 0x4fd3, {0xae, 0x5f, 0xb2, 0xde, 0x98, 0x9e, 0xc8, 0x25}};
        for (const auto& control : interface_paths(kind)) {
            if (control.find(L"vid_057e&pid_2069&mi_01") == control.npos || parent(control, 1) != device) continue;
            const auto open = [](const std::wstring& name) {
                return Handle(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                          nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
            };
            auto hid = open(path), file = open(control);
            Setup setup;
            switch2::Sticks sticks;
            if (!hid || !file || !setup.connect(file.get()) || !setup.start(sticks)) continue;
            found.push_back(std::make_shared<Pro>(std::move(hid), sticks, focused_));
            open_[path] = found.back();
            break;
        }
    }
    return found;
}

} // namespace platform
