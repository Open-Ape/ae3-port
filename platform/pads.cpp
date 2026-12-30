#include "pads.h"

#include "polled_controllers.h"
#include "settings.h"
#include "sony_controllers.h"
#include "switch2_controllers.h"

#include <initguid.h>

#include <cfgmgr32.h>
#include <devpkey.h>
#include <hidclass.h>

#include <algorithm>
#include <thread>

namespace platform {

bool program_has_focus() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

std::vector<std::wstring> hid_paths() {
    return interface_paths(GUID_DEVINTERFACE_HID);
}

std::vector<std::wstring> interface_paths(GUID kind) {
    std::wstring all;
    for (int tries = 0; tries < 3; ++tries) { // the list can grow between the two questions
        ULONG size = 0;
        if (CM_Get_Device_Interface_List_SizeW(&size, &kind, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return {};
        all.assign(size, L'\0');
        const auto got = CM_Get_Device_Interface_ListW(&kind, nullptr, all.data(), size, CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
        if (got == CR_SUCCESS) break;
        all.clear();
        if (got != CR_BUFFER_SMALL) return {};
    }
    std::vector<std::wstring> paths;
    for (std::size_t at = 0; at < all.size() && all[at];) {
        paths.emplace_back(all.c_str() + at);
        at += paths.back().size() + 1;
        CharLowerW(paths.back().data());
    }
    return paths;
}

std::optional<DWORD> device_node(const std::wstring& path) {
    wchar_t name[MAX_DEVICE_ID_LEN]{};
    ULONG size = sizeof name;
    DEVPROPTYPE type{};
    DEVINST node{};
    if (CM_Get_Device_Interface_PropertyW(path.c_str(), &DEVPKEY_Device_InstanceId, &type, reinterpret_cast<BYTE*>(name), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_STRING || CM_Locate_DevNodeW(&node, name, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return {};
    return node;
}

bool software_bus(std::wstring_view highest) { return highest.starts_with(L"ROOT\\") && !highest.starts_with(L"ROOT\\ACPI_HAL\\"); }

bool made_up(const std::wstring& path) {
    const auto node = device_node(path);
    if (!node) return false;
    wchar_t highest[MAX_DEVICE_ID_LEN]{};
    DEVINST above = 0;
    for (DEVINST at = *node; CM_Get_Parent(&above, at, 0) == CR_SUCCESS; at = above) // the root itself has no parent
        if (CM_Get_Device_IDW(at, highest, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return false;
    CharUpperW(highest);
    return software_bus(highest);
}

// Looks for controllers on threads of its own: when Windows says that something was plugged in, and every few seconds.
class Pads::Search {
public:
    explicit Search(Pads& pads) : pads_(pads), sony_(pads.options_.focused), switch2_(pads.options_.focused),
        polled_(pads.options_.focused, [&pads](auto c) { pads.add(std::move(c)); }) {
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof filter;
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = GUID_DEVINTERFACE_HID;
        if (CM_Register_Notification(&filter, this, changed, &notice_) != CR_SUCCESS) notice_ = nullptr;
        thread_ = std::thread([this] { run(); });
    }
    ~Search() {
        if (notice_) CM_Unregister_Notification(notice_);
        SetEvent(stop_.get());
        // A question to a controller that has gone out of reach takes seconds, and there can be several in a row.
        do CancelSynchronousIo(thread_.native_handle());
        while (WaitForSingleObject(thread_.native_handle(), 20) == WAIT_TIMEOUT);
        thread_.join();
    }

private:
    static DWORD CALLBACK changed(HCMNOTIFICATION, PVOID self, CM_NOTIFY_ACTION what, PCM_NOTIFY_EVENT_DATA, DWORD) {
        auto& search = *static_cast<Search*>(self);
        const bool come = what == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL, gone = what == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL;
        if (come) SetEvent(search.look_.get()); // one of Sony's says itself when it is gone
        if (come || gone) search.polled_.look_soon();
        return ERROR_SUCCESS;
    }

    void run() {
        const HANDLE events[]{stop_.get(), look_.get()};
        for (int soon = 0;;) {
            pads_.sweep();
            const auto paths = hid_paths();
            for (auto& found : sony_.look(paths)) pads_.add(std::move(found));
            for (auto& found : switch2_.look(paths)) pads_.add(std::move(found));
            const auto woken = WaitForMultipleObjects(2, events, FALSE, soon ? 700 : 5000);
            if (woken == WAIT_OBJECT_0) return;
            soon = woken == WAIT_OBJECT_0 + 1 ? 3 : std::max(0, soon - 1); // a device may not be ready when it is announced
        }
    }

    Pads& pads_;
    SonyControllers sony_;
    Switch2Controllers switch2_;
    PolledControllers polled_;
    Handle stop_ = make_event(true), look_ = make_event(false);
    HCMNOTIFICATION notice_ = nullptr;
    std::thread thread_;
};

Pads::Pads(Options options) : options_(std::move(options)) {
    if (!options_.focused) options_.focused = program_has_focus;
    if (!options_.key_down) options_.key_down = key_is_down;
    if (options_.search) search_ = std::make_unique<Search>(*this);
}

Pads::~Pads() { search_.reset(); }

void Pads::add(std::shared_ptr<Controller> controller) {
    const std::lock_guard hold(lock_);
    Source source;
    source.controller = std::move(controller);
    sources_.push_back(std::move(source));
}

// Join a departed controller's worker outside the lock and off the game thread.
void Pads::sweep() {
    std::vector<std::shared_ptr<Controller>> old;
    const std::lock_guard hold(lock_);
    for (auto& source : sources_)
        if (source.controller->gone()) old.push_back(std::move(source.controller));
    std::erase_if(sources_, [](const Source& source) { return !source.controller; });
}

std::array<ae3::Pad, 2> Pads::read_both() {
    static const Settings defaults;
    const auto& settings = options_.settings ? *options_.settings : defaults;
    const bool focused = options_.focused();
    const bool awake = focused || settings.controllers_in_background; // the keyboard only plays while the program is in front
    const double now = options_.clock();
    std::array<std::optional<Controls>, 2> players;
    {
        const std::lock_guard hold(lock_);
        players = assign_players(sources_, settings, awake, now);
    }
    auto first = players[0].value_or(Controls{});
    if (focused) first = together(first, keyboard_.read(settings.keys, options_.key_down));
    return {to_pad(first), players[1] ? to_pad(*players[1]) : ae3::Pad{}};
}

ae3::Pad Pads::read(unsigned port) {
    return port < 2 ? read_both()[port] : ae3::Pad{};
}

void Pads::rumble(unsigned port, bool small, std::uint8_t large) {
    if (port >= 2) return;
    const Force force{small, large, options_.settings ? options_.settings->rumble : 100};
    const std::lock_guard hold(lock_);
    for (const auto& source : sources_)
        if (source.player == port + 1 && !source.spare) source.controller->order(force);
}

Pads::BoxInput Pads::buttons_for_box() const {
    if (!options_.focused()) return {};
    BoxInput buttons;
    const std::lock_guard hold(lock_);
    for (const auto& source : sources_) {
        const auto latest = source.controller->latest();
        if (latest.silent || source.controller->gone()) continue;
        auto& pad = buttons[source.controller->id];
        pad.model = source.controller->model;
        pad.held |= latest.reading.now.buttons;
        pad.steam = source.controller->from_steam();
        if (latest.faces.cross.when > pad.faces.cross.when) pad.faces.cross = latest.faces.cross;
        if (latest.faces.circle.when > pad.faces.circle.when) pad.faces.circle = latest.faces.circle;
    }
    return buttons;
}

std::vector<Device> Pads::devices(bool with_travel) const {
    std::vector<Device> out;
    const std::lock_guard hold(lock_);
    for (const bool spare : {false, true}) // whoever looks for an ID finds the connection that is used
        for (const auto& source : sources_)
            if (const auto& pad = *source.controller; source.spare == spare && !pad.gone()) {
                const auto latest = pad.latest();
                out.push_back({pad.id, pad.name, pad.model, pad.connection, spare ? 0 : source.player, spare ? pad.id : "",
                               latest.reading.now, pad.from_steam(), latest.silent, latest.faces});
                if (with_travel) out.back().travel = Device::Travel{latest.reading.usual_left, latest.reading.usual_right};
            }
    return out;
}

std::vector<std::string> Pads::names() const {
    std::vector<std::string> out;
    for (const auto& d : devices()) {
        if (!d.same_as.empty()) out.push_back(d.name + ", second connection");
        else if (d.player) out.push_back(d.name + ", port " + std::to_string(d.player));
        else out.push_back(d.name + ", press a button");
    }
    out.emplace_back("keyboard, port 1");
    return out;
}

} // namespace platform
