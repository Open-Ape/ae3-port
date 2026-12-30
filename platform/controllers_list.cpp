#include "controllers_list.h"

#include "pads.h"
#include "setting_words.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <sstream>
#include <thread>

namespace platform {
namespace {

// The display name comes from a device. Even a newline must stay inside its JSON string.
std::string quoted_text(std::string_view value) {
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c < ' ') {
            constexpr char digits[] = "0123456789abcdef";
            out += "\\u00";
            out += digits[c >> 4];
            out += digits[c & 15];
        } else {
            if (c == '"' || c == '\\') out += '\\';
            out += static_cast<char>(c);
        }
    }
    return out + '"';
}

// Drain a final newline as well, so it cannot hide the end of a pipe.
bool listening(HANDLE input) {
    DWORD available = 0;
    const auto type = GetFileType(input);
    if (type != FILE_TYPE_PIPE) return type == FILE_TYPE_CHAR && GetConsoleMode(input, &available);
    if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) return false;
    if (!available) return true;
    char discard[256];
    DWORD read = 0;
    return ReadFile(input, discard, sizeof discard, &read, nullptr) != FALSE;
}

bool send_line(const std::vector<Device>& devices) {
    const auto line = controllers_json(devices) + '\n';
    DWORD sent = 0;
    return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line.data(), static_cast<DWORD>(line.size()), &sent, nullptr) && sent == line.size();
}

} // namespace

std::string controllers_json(std::span<const Device> devices) {
    std::ostringstream out;
    out << R"({"controllers":[)";
    const char* comma = "";
    for (const auto& d : devices) {
        const auto& p = d.now;
        out << comma << R"({"id":)" << quoted_text(d.id) << R"(,"name":)" << quoted_text(d.name)
            << R"(,"model":)" << quoted_text(d.model) << R"(,"connection":)" << quoted_text(d.connection)
            << R"(,"same_as":)" << quoted_text(d.same_as) << R"(,"buttons":[)";
        comma = "";
        for (const auto& button : physical_buttons())
            if (p.buttons & button.bit) {
                out << comma << quoted_text(button.name);
                comma = ",";
            }
        out << R"(],"left":[)" << +p.left.x << ',' << +p.left.y << R"(],"right":[)" << +p.right.x << ',' << +p.right.y
            << R"(],"l2":)" << +p.l2 << R"(,"r2":)" << +p.r2;
        // A Pro tap can start and finish between lines. Both reports use the
        // same steady clock, even when the launcher reads them together.
        if (d.model == "switch2" || d.model == "xbox") {
            if (d.faces.cross.sequence) out << R"(,"cross_down_ms":)" << std::llround(d.faces.cross.when * 1000);
            if (d.faces.circle.sequence) out << R"(,"circle_down_ms":)" << std::llround(d.faces.circle.when * 1000);
            if (d.steam) out << R"(,"steam":true)";
        }
        out << '}';
        comma = ",";
    }
    out << "]}";
    return out.str();
}

int list_controllers() {
    Pads::Options options;
    options.focused = [] { return true; };
    options.key_down = [](std::uint8_t) { return false; };
    Pads pads(std::move(options));

    (void)pads.read_both();
    auto previous = pads.devices(false); // The launcher sees raw coordinates only.
    if (!send_line(previous)) return 1; // even an already closed input gets the first line

    // A launcher that closes the page may stop reading before it closes input. A full output pipe
    // blocks the writer, so watch input separately and cancel a pending write on shutdown.
    bool failed = false;
    std::jthread writer([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(17));
            if (stop.stop_requested()) break;
            (void)pads.read_both();
            auto devices = pads.devices(false);
            if (devices == previous) continue;
            if (!send_line(devices)) {
                failed = !stop.stop_requested();
                break;
            }
            previous = std::move(devices);
        }
    });
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    while (listening(input) && WaitForSingleObject(writer.native_handle(), 17) == WAIT_TIMEOUT) {}
    writer.request_stop();
    do CancelSynchronousIo(writer.native_handle());
    while (WaitForSingleObject(writer.native_handle(), 17) == WAIT_TIMEOUT);
    writer.join();
    return failed ? 1 : 0;
}

} // namespace platform
