// The interpreter is not changed for this. The linker puts the functions below in front of the four functions through
// which its memory reaches the sound chip (--wrap, see build.sh), so this needs GNU ld or lld.
#include "session.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include <utility>

// The chip's clock and the "who is it" function are private there, and there is no other way to ask.
#define private public
#include "emulator/devices/iop_spu2.h"
#undef private
#include "emulator/imports/iop_imports.h"
#include "ps2x/iop/iop_audio.h"

namespace session {
namespace {

using Chip = ps2x::iop::detail::IopSpu2;

// Addresses in sg2iopm1.irx and libsd.irx, relative to where the module was loaded.
constexpr std::uint32_t driver_transfer_thread = 0x48F8, driver_jobs_done = 0x48F0, driver_transfer_state = 0x48F4,
                        driver_stream_state = 0x490C, driver_stream_read = 0x4900, driver_stream_write = 0x48FC, driver_stream_jobs = 0x9588,
                        driver_refill_buffer = 0xA588;

// Instructions of the driver's two threads before which the driver has an interruption_point: a command is called, the input's
// position is taken for the answer, the input's variables are set (six places), a job is noted as done (three), the type of an effect is looked at (two); in the library, the use of a channel
// and its handler change, and a thread begins to wait for a transfer and learns that it is done, and the
// type and the delay of an effect are read.
constexpr std::uint32_t driver_points[] = {0x3AB8, 0x3CD0, 0x3760, 0x3778, 0x3780, 0x37B0, 0x3854, 0x52C, 0x58C, 0x608, 0x144, 0x29C};
// One more is the call of memcpy that comes from driver_copies; the interrupt has its own from interrupt_copies.
constexpr std::uint32_t driver_copies = 0x3798, interrupt_copies = 0x35D4, driver_memcpy = 0x4298;
constexpr std::uint32_t library_points[] = {0x1FE0, 0x418C, 0x1B9C, 0x1BC4, 0xC84, 0xE50};
constexpr std::uint32_t library_interrupt_begin = 0x29A8, library_interrupt_end = 0x2F4C;

class Recorder* current = nullptr;

class Recorder final : public replay::Player {
public:
    explicit Recorder(replay::Tape& tape, Session& out) : Player(tape), out_(out) {
        current = this;
        ps2x::iop::setAudioSink([](void* user, const std::int16_t* frames, std::size_t count) {
            auto& samples = static_cast<Recorder*>(user)->out_.samples;
            samples.insert(samples.end(), frames, frames + count * 2);
        }, this);
    }
    ~Recorder() override {
        ps2x::iop::setAudioSink(nullptr, nullptr);
        current = nullptr;
    }

    void access(const Chip& chip, Access::Kind kind, std::uint32_t place, std::uint32_t value) {
        chip_ = &chip;
        out_.accesses.push_back({*chip.m_clock, place, value, kind, thread_of(chip.traceContext())});
    }

    // Runs before each instruction of the interpreter.
    void instruction(std::uint32_t program) {
        if (!driver_ || !chip_) return;
        program &= 0x1FFFFFFF;
        const std::uint32_t place = program - *driver_;
        if (place == driver_copies) copy_is_next_ = true;
        if (place == interrupt_copies) interrupt_copy_is_next_ = true;
        const bool copy = place == driver_memcpy && !std::exchange(interrupt_copy_is_next_, false) && std::exchange(copy_is_next_, false);
        if (!copy && std::ranges::find(driver_points, place) == std::end(driver_points) &&
            std::ranges::find(library_points, program - library_) == std::end(library_points)) return;
        const Thread thread = copy ? Thread::call : thread_of(chip_->traceContext());
        if (thread == Thread::call || thread == Thread::transfers)
            out_.accesses.push_back({*chip_->m_clock, 0, 0, Access::point, thread});
    }

    std::optional<Transfer> sent; // what dmaWrite was given, until the transfer is noted

    // Moves it to the session and gives its number there.
    std::uint32_t keep_transfer() {
        out_.data.push_back(sent ? std::move(*sent) : Transfer{});
        sent.reset();
        return static_cast<std::uint32_t>(out_.data.size() - 1);
    }

    // The clock of the IOP, also between two accesses.
    [[nodiscard]] std::uint64_t cycle() { return iop().debugSnapshot().emulatorCycles; }

private:
    [[nodiscard]] std::uint32_t word(std::uint32_t address) {
        std::uint32_t value = 0;
        if (!iop().readMemory(address, &value, sizeof(value))) throw std::runtime_error("cannot read the driver's memory");
        return value;
    }

    Thread thread_of(std::uint64_t context) {
        const auto program = static_cast<std::uint32_t>(context) & 0x1FFFFFFF;
        const auto thread = static_cast<std::uint32_t>(context >> 32);
        if (!driver_) return Thread::stranger;
        const bool from_interrupt = program - library_ >= library_interrupt_begin && program - library_ < library_interrupt_end;
        if (from_interrupt) return Thread::interrupt;
        if (thread == word(*driver_ + driver_transfer_thread)) return Thread::transfers;
        return in_call_ ? Thread::call : Thread::stranger;
    }

    void message(std::string_view text) override {
        // "[IOP] loaded IRX id=2 entry=0x... base=0x... start=0": the only place where the base is told.
        if (const auto at = text.find(" base=0x"); at != std::string_view::npos && text.starts_with("[IOP] loaded IRX"))
            last_base_ = static_cast<std::uint32_t>(std::stoul(std::string(text.substr(at + 8)), nullptr, 16));
    }
    // The game puts its modules into memory itself, and then only the image tells which one it is: the name inside.
    void before_iop_load(std::uint32_t address, const Bytes&) override {
        std::string head(0x100, '\0');
        (void)iop().readMemory(address, head.data(), head.size());
        image_name_ = head.find("sg2iop_driver") != head.npos ? "sg2iopm1.irx" : head.find("Sound_Device_Library") != head.npos ? "libsd.irx" : "";
    }
    void after_load(const std::string& path, const ps2x::iop::ModuleLoadResult& result) override {
        if (result.moduleId <= 0 || !last_base_) return;
        std::string name = path.empty() ? image_name_ : path.substr(path.find_last_of(":/\\") + 1);
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        name = name.substr(0, name.find(';'));
        out_.modules[name] = *last_base_;
        if (name == "libsd.irx") library_ = *last_base_;
        if (name == "sg2iopm1.irx") driver_ = *last_base_;
        last_base_.reset();
    }
    void iop_reset() override {
        if (driver_) throw std::runtime_error("the IOP was reset after the sound driver was loaded; this is not handled");
        out_.accesses.clear();
        out_.samples.clear();
        out_.data.clear();
    }

    void before_rpc(const ps2x::iop::RpcRequest& request, bool from_iop, std::uint32_t source) override {
        in_call_ = driver_ && request.sid == 0x11223344;
        if (!in_call_) return;
        Call call;
        call.cycle = cycle();
        call.first = out_.accesses.size();
        call.function = request.function;
        call.wanted = request.receive.size;
        if (from_iop) {
            call.commands.resize(request.send.size);
            (void)iop().readMemory(source, call.commands.data(), call.commands.size());
        }
        call.before = {word(*driver_ + driver_jobs_done), word(*driver_ + driver_transfer_state), word(*driver_ + driver_stream_state),
                       word(*driver_ + driver_stream_read), word(*driver_ + driver_stream_write)};
        stream_read_ = word(*driver_ + driver_stream_read);
        request_ = request;
        out_.calls.push_back(std::move(call));
    }
    void guest_read(std::uint32_t address, std::span<const std::uint8_t> data) override {
        if (in_call_ && address == request_.send.address && data.size() == request_.send.size)
            out_.calls.back().commands.assign(data.begin(), data.end());
    }
    void guest_write(std::uint32_t address, std::span<const std::uint8_t> data) override {
        if (in_call_ && address == request_.receive.address) out_.calls.back().answer.assign(data.begin(), data.end());
    }
    void after_rpc(const ps2x::iop::RpcRequest&) override {
        if (!in_call_) return;
        in_call_ = false;
        Call& call = out_.calls.back();
        call.last = out_.accesses.size();
        call.end_cycle = cycle();
        const std::uint32_t read = word(*driver_ + driver_stream_read);
        if (read == stream_read_ || word(*driver_ + driver_stream_state) != 1) return;
        // The job that was taken last is a refill; all of its record but the type is still there.
        const std::uint32_t job = *driver_ + driver_stream_jobs + (read + 127) % 128 * 32;
        const std::uint32_t channels = word(job + 12), source = word(job + 16), size = word(job + 24);
        if (channels == 0) return;
        Transfer transfer{source, Bytes(size / (0x800 / channels) * 0x800)};
        if (iop().readMemory(source, transfer.data.data(), transfer.data.size())) call.stream_data = std::move(transfer);
    }
    void iop_written(std::uint32_t address, std::span<const std::uint8_t> data) override {
        out_.writes.push_back({out_.calls.size(), out_.accesses.size(), address, Bytes(data.begin(), data.end())});
    }

    Session& out_;
    const Chip* chip_ = nullptr; // known from the first access on; before that there is nothing to interrupt
    std::uint32_t library_ = 0;
    std::optional<std::uint32_t> driver_;
    std::optional<std::uint32_t> last_base_;
    std::string image_name_;
    bool in_call_ = false;
    bool copy_is_next_ = false, interrupt_copy_is_next_ = false;
    std::uint32_t stream_read_ = 0;
    ps2x::iop::RpcRequest request_;

    friend Session session::play(const std::string&);
};

} // namespace

Session play(const std::string& recording) {
    Session out;
    replay::Tape tape(recording);
    Recorder recorder(tape, out);
    out.complete = recorder.play();
    out.end_cycle = recorder.cycle();
    out.counts = recorder.counts;
    return out;
}

} // namespace session

extern "C" {
using session::Access;

std::optional<ps2x::iop::detail::IopImportCall> __real__ZNK4ps2x3iop6detail17IopImportRegistry6decodeEj(const ps2x::iop::detail::IopImportRegistry*, std::uint32_t);
std::optional<ps2x::iop::detail::IopImportCall> __wrap__ZNK4ps2x3iop6detail17IopImportRegistry6decodeEj(const ps2x::iop::detail::IopImportRegistry* imports, std::uint32_t program) {
    if (session::current) session::current->instruction(program);
    return __real__ZNK4ps2x3iop6detail17IopImportRegistry6decodeEj(imports, program);
}

std::uint16_t __real__ZN4ps2x3iop6detail7IopSpu26read16Ej(session::Chip*, std::uint32_t);
void __real__ZN4ps2x3iop6detail7IopSpu27write16Ejt(session::Chip*, std::uint32_t, std::uint16_t);
void __real__ZN4ps2x3iop6detail7IopSpu28dmaWriteEjPKhjj(session::Chip*, std::uint32_t, const std::uint8_t*, std::uint32_t, std::uint32_t);
void __real__ZN4ps2x3iop6detail7IopSpu213setStatusBitsEjt(session::Chip*, std::uint32_t, std::uint16_t);

std::uint16_t __wrap__ZN4ps2x3iop6detail7IopSpu26read16Ej(session::Chip* chip, std::uint32_t address) {
    const std::uint16_t value = __real__ZN4ps2x3iop6detail7IopSpu26read16Ej(chip, address);
    if (session::current) session::current->access(*chip, Access::read, address - session::Chip::kBase, value);
    return value;
}
void __wrap__ZN4ps2x3iop6detail7IopSpu27write16Ejt(session::Chip* chip, std::uint32_t address, std::uint16_t value) {
    if (session::current) session::current->access(*chip, Access::write, address - session::Chip::kBase, value);
    __real__ZN4ps2x3iop6detail7IopSpu27write16Ejt(chip, address, value);
}
void __wrap__ZN4ps2x3iop6detail7IopSpu28dmaWriteEjPKhjj(session::Chip* chip, std::uint32_t core, const std::uint8_t* data,
                                                      std::uint32_t bytes, std::uint32_t source) {
    if (session::current) session::current->sent = session::Transfer{source, {data, data + bytes}};
    __real__ZN4ps2x3iop6detail7IopSpu28dmaWriteEjPKhjj(chip, core, data, bytes, source);
}
// Called once at the start of each DMA transfer, after dmaWrite if the data goes to the chip.
void __wrap__ZN4ps2x3iop6detail7IopSpu213setStatusBitsEjt(session::Chip* chip, std::uint32_t core, std::uint16_t bits) {
    if (auto* recorder = session::current) {
        const bool to_chip = recorder->sent.has_value();
        recorder->access(*chip, to_chip ? Access::send : Access::receive, core, recorder->keep_transfer());
    }
    __real__ZN4ps2x3iop6detail7IopSpu213setStatusBitsEjt(chip, core, bits);
}
}
