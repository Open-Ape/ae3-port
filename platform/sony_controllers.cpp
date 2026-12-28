#include "sony_controllers.h"

#include "sony.h"

#include <hidsdi.h>

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <thread>

namespace platform {
namespace {

using sony::Link;
using sony::Model;

struct Known {
    unsigned product;
    Model model;
    const char* name;
};
constexpr unsigned sony_vendor = 0x054C;
constexpr Known known[]{
    {0x0CE6, Model::dualsense, "DualSense"},
    {0x0DF2, Model::dualsense, "DualSense Edge"},
    {0x05C4, Model::dualshock4, "DualShock 4"},
    {0x09CC, Model::dualshock4, "DualShock 4"},
};

const Known* find(unsigned vendor, unsigned product) {
    const auto at = std::ranges::find(known, product, &Known::product);
    return vendor == sony_vendor && at != std::end(known) ? at : nullptr;
}

struct Opened {
    Handle device;
    Known about{};
    Link link = Link::usb;
    std::size_t input = 0, output = 0; // the longest reports; Windows wants buffers of exactly this size
    bool new_firmware = false, writable = true, made_up = false;
    std::string token;
};

// The number that both ways to a controller have in common: its radio address, as 12 digits.
std::string digits(const std::wstring& text) {
    std::string out;
    for (const auto c : text)
        if (c < 128 && std::iswxdigit(c)) out += static_cast<char>(std::towlower(c));
    return out.size() == 12 && out != "000000000000" ? out : std::string{};
}

std::string address(std::span<const std::uint8_t> feature) { // the lowest byte comes first
    std::string out;
    for (std::size_t i = 6; i >= 1; --i)
        for (const int half : {feature[i] >> 4, feature[i] & 15}) out += "0123456789abcdef"[half];
    return out == "000000000000" ? std::string{} : out;
}

bool open(const std::wstring& path, const Known& about, Opened& to) {
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    // Questions go through a handle of their own: on one for overlapped transfers they may not wait.
    Handle ask(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, share, nullptr, OPEN_EXISTING, 0, nullptr));
    to.writable = static_cast<bool>(ask);
    if (!ask) ask = Handle(CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!ask) return false;
    PHIDP_PREPARSED_DATA data = nullptr;
    if (!HidD_GetPreparsedData(ask.get(), &data)) return false;
    HIDP_CAPS caps{};
    const auto read = HidP_GetCaps(data, &caps);
    HidD_FreePreparsedData(data);
    if (read != HIDP_STATUS_SUCCESS || caps.UsagePage != 1 || caps.Usage != 5) return false; // 1, 5: a game pad
    to.about = about, to.input = caps.InputReportByteLength, to.output = caps.OutputReportByteLength;
    // The service of Bluetooth for such devices. Wine's paths do not name it, but the reports tell: 64 bytes by cable, 78 (DualSense) or 547 by radio.
    to.link = path.find(L"{00001124-") != path.npos || caps.InputReportByteLength > 64 ? Link::bluetooth : Link::usb;
    to.made_up = made_up(path);

    std::vector<std::uint8_t> feature(std::max<std::size_t>(caps.FeatureReportByteLength, 64));
    const auto get = [&](std::uint8_t number) {
        std::ranges::fill(feature, std::uint8_t{0});
        feature[0] = number;
        return HidD_GetFeature(ask.get(), feature.data(), static_cast<ULONG>(feature.size())) != FALSE;
    };
    std::string serial;
    if (to.link == Link::bluetooth) {
        for (const auto number : sony::waking_features(about.model)) (void)get(number);
        wchar_t text[128]{};
        if (HidD_GetSerialNumberString(ask.get(), text, sizeof text - sizeof(wchar_t))) serial = digits(text);
    } else if (get(about.model == Model::dualsense ? 0x09 : 0x12)) {
        serial = address(feature);
    }
    if (about.model == Model::dualsense && get(0x20))
        to.new_firmware = (feature[44] | feature[45] << 8) >= 0x0224; // 2.36

    // The address stays the same on another plug and by radio. One that is made up has a new one each time.
    to.token = device_token(serial.empty() || to.made_up ? path : std::wstring(serial.begin(), serial.end()));
    to.device = Handle(CreateFileW(path.c_str(), GENERIC_READ | (to.writable ? GENERIC_WRITE : 0), share, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OVERLAPPED, nullptr));
    return static_cast<bool>(to.device);
}

class SonyController final : public Controller {
public:
    SonyController(Opened opened, Focused focused)
        : Controller(opened.about.name, opened.about.model == Model::dualsense ? "dualsense" : "dualshock4",
                     opened.made_up ? "other" : opened.link == Link::usb ? "usb" : "bluetooth", opened.token),
          o_(std::move(opened)), focused_(std::move(focused)), thread_([this] { run(); }) {
        set_made_up(o_.made_up);
    }
    ~SonyController() override {
        SetEvent(stop_.get());
        thread_.join();
    }

private:
    struct Transfer {
        std::vector<std::uint8_t> bytes;
        Handle done = make_event(true);
        OVERLAPPED state{};
        bool under_way = false;
    };

    bool start(Transfer& t, bool write) {
        t.state = {};
        t.state.hEvent = t.done.get();
        const auto size = static_cast<DWORD>(t.bytes.size());
        const BOOL ok = write ? WriteFile(o_.device.get(), t.bytes.data(), size, nullptr, &t.state)
                              : ReadFile(o_.device.get(), t.bytes.data(), size, nullptr, &t.state);
        return t.under_way = ok || GetLastError() == ERROR_IO_PENDING;
    }
    bool finish(Transfer& t, DWORD& size, bool wait) {
        t.under_way = false;
        return GetOverlappedResult(o_.device.get(), &t.state, &size, wait) != FALSE;
    }
    bool send(Transfer& t, Force force) {
        t.bytes = sony::rumble_report(o_.about.model, o_.link, force, counter_++, o_.new_firmware);
        t.bytes.resize(std::max(t.bytes.size(), o_.output));
        return start(t, true);
    }

    void run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        Transfer in, out;
        in.bytes.resize(o_.input);
        double heard = seconds();
        unsigned refused = 0; // orders for the motors, in a row. After some it only tries now and then
        double refused_at = 0;
        const auto went = [&](bool well) { refused = well ? 0 : refused + 1, refused_at = seconds(); };
        bool stopping = false;
        for (;;) {
            if (!in.under_way && !start(in, false)) break;
            if (o_.writable && !out.under_way && (refused < 5 || seconds() - refused_at > 3))
                if (const auto force = force_due(focused_()); force && !send(out, *force)) went(false);
            const HANDLE events[]{stop_.get(), in.done.get(), out.done.get()};
            const auto woken = WaitForMultipleObjects(out.under_way ? 3 : 2, events, FALSE, motors_busy() ? 20 : 250);
            if (woken == WAIT_OBJECT_0) {
                stopping = true;
                break;
            }
            DWORD size = 0;
            if (out.under_way && HasOverlappedIoCompleted(&out.state)) went(finish(out, size, false));
            if (woken == WAIT_OBJECT_0 + 1) {
                if (!finish(in, size, false)) break; // unplugged, or switched off
                if (const auto now = sony::read_report(o_.about.model, o_.link, std::span(in.bytes).first(size))) publish(*now), heard = seconds();
            }
            // They send all the time, also when nothing changes. By radio one can go out of reach long before Windows gives it
            // up, and the hero would run on for ever.
            if (seconds() - heard > 0.5) fall_silent();
        }
        DWORD size = 0;
        if (stopping && o_.writable && motors_busy()) { // the motors would run on for some seconds
            if (out.under_way && WaitForSingleObject(out.done.get(), 100) == WAIT_OBJECT_0) (void)finish(out, size, false);
            if (!out.under_way && send(out, {})) WaitForSingleObject(out.done.get(), 100);
        }
        CancelIoEx(o_.device.get(), nullptr);
        for (auto* t : {&in, &out})
            if (t->under_way) (void)finish(*t, size, true); // Windows writes into the buffers until then
        leave();
    }

    Opened o_;
    Focused focused_;
    Handle stop_ = make_event(true);
    std::uint8_t counter_ = 0;
    std::thread thread_; // the last one: it uses the others
};

} // namespace

unsigned number_in_path(const std::wstring& path, const wchar_t* which) {
    const auto at = path.find(which);
    if (at == path.npos || at + 4 >= path.size()) return 0;
    std::wstring number;
    for (auto i = at + 4; i < path.size() && std::iswxdigit(path[i]); ++i) number += path[i];
    if (number.size() > 4) number.erase(0, number.size() - 4); // by radio the kind of number stands before it
    return number.empty() ? 0 : static_cast<unsigned>(std::wcstoul(number.c_str(), nullptr, 16));
}

bool SonyControllers::knows(unsigned vendor, unsigned product) { return find(vendor, product) != nullptr; }

std::vector<std::shared_ptr<Controller>> SonyControllers::look(const std::vector<std::wstring>& paths) {
    std::vector<std::shared_ptr<Controller>> fresh;
    std::erase_if(open_, [](const auto& entry) {
        const auto controller = entry.second.lock();
        return !controller || controller->gone();
    });
    for (const auto& path : paths) {
        const auto* about = find(number_in_path(path, L"vid"), number_in_path(path, L"pid"));
        if (!about || open_.contains(path)) continue;
        Opened opened;
        if (!open(path, *about, opened)) continue; // another program may hold it; the next look tries again
        fresh.push_back(std::make_shared<SonyController>(std::move(opened), focused_));
        open_[path] = fresh.back();
    }
    return fresh;
}

} // namespace platform
