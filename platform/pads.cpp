#include "pads.h"

#include "polled_controllers.h"
#include "sony_controllers.h"
#include "switch2_controllers.h"

#include <initguid.h>

#include <cfgmgr32.h>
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
    controllers_.push_back(std::move(controller));
}

// Those that are gone end here, outside of the lock and not on the game's thread: their own threads have to finish first.
void Pads::sweep() {
    std::vector<std::shared_ptr<Controller>> old;
    const std::lock_guard hold(lock_);
    for (auto& c : controllers_)
        if (c->gone()) ports_.gone(c->id()), old.push_back(std::move(c));
    std::erase(controllers_, nullptr);
}

ae3::Pad Pads::read(unsigned port) {
    if (port >= Ports::count) return {};
    const bool focused = options_.focused(), awake = focused || options_.in_background;
    bool connected = port == 0;
    Controls now;
    {
        const std::lock_guard hold(lock_);
        for (const auto& c : controllers_) {
            if (c->gone()) ports_.gone(c->id());
            else if (awake) ports_.see(c->id(), c->serial(), c->controls());
        }
        for (const auto& c : controllers_)
            if (c->id() == ports_.at(port)) {
                connected = true;
                if (awake) now = c->controls();
            }
    }
    if (port == 0 && focused) now = together(now, keyboard_.read(options_.keys, options_.key_down));
    return connected ? to_pad(now) : ae3::Pad{};
}

void Pads::rumble(unsigned port, bool small, std::uint8_t large) {
    const std::lock_guard hold(lock_);
    for (const auto& c : controllers_)
        if (port < Ports::count && c->id() == ports_.at(port)) c->order({small, large});
}

std::vector<std::string> Pads::names() const {
    std::vector<std::string> out;
    const std::lock_guard hold(lock_);
    for (const auto& c : controllers_) {
        if (c->gone()) continue;
        std::string text = c->name() + ", press a button";
        for (unsigned p = 0; p < Ports::count; ++p)
            if (ports_.at(p) == c->id()) text = c->name() + ", port " + std::to_string(p + 1);
        out.push_back(std::move(text));
    }
    out.emplace_back("keyboard, port 1");
    return out;
}

} // namespace platform
