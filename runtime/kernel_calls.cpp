#include "kernel_calls.h"

#include "clock.h"
#include "faults.h"
#include "graphics.h"
#include "hardware.h"
#include "kernel.h"
#include "log.h"
#include "sif.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include <vector>

namespace ae3 {
namespace {

constexpr std::uint64_t call_time = 600; // about two millionths of a second

// All addresses in this file are those of the American version. answer_kernel_calls() finds out where they lie in the one that runs.

std::int32_t a(const GameCall &call, std::size_t index) { return static_cast<std::int32_t>(call.integers[index]); }
std::uint32_t u(const GameCall &call, std::size_t index) { return static_cast<std::uint32_t>(call.integers[index]); }

// The first megabyte is the kernel's own memory. Sony's library looks for the table of kernel calls in it, exchanges some of them and copies
// pieces of code there. Nothing of that is ever carried out, but what the library reads back is what it has written.
constexpr Range kernel_memory{0x80000000, 0x80100000};
constexpr Address call_table = 0x80015000; // the library searches for it, so any place will do
constexpr std::uint32_t call_count = 256;
std::vector<std::uint8_t> kernel_bytes;

void *kernel_place(std::uint32_t address, std::uint32_t size)
{
    address = (address & 0x1FFFFFFF) | kernel_memory.start; // the library uses both views
    if (std::uint64_t{address} + size > kernel_memory.end)
        throw std::runtime_error("uses memory of the kernel that is not there");
    return kernel_bytes.data() + (address - kernel_memory.start);
}
void *place(std::uint32_t address, std::uint32_t size)
{
    const bool kernels = address >= kernel_memory.start || address < ram.start;
    return kernels ? kernel_place(address, size) : at<void>(address);
}

std::int64_t nothing(GameCall &) { return 0; }

std::int64_t copy_words(GameCall &c)
{
    const std::uint32_t size = u(c, 2) & ~3u;
    std::memmove(place(u(c, 0), size), place(u(c, 1), size), size);
    return 0;
}

std::int64_t find_word(GameCall &c)
{
    for (std::uint32_t i = u(c, 0); i < u(c, 1); i += 4)
        if (std::memcmp(kernel_place(i, 4), &c.integers[2], 4) == 0)
            return static_cast<std::int32_t>(i);
    return 0;
}

std::int64_t set_call(GameCall &c)
{
    std::memcpy(kernel_place(call_table + u(c, 0) % call_count * 4, 4), &c.integers[1], 4);
    return 0;
}

std::int64_t get_call(GameCall &c)
{
    std::int32_t value;
    std::memcpy(&value, kernel_place(call_table + u(c, 0) % call_count * 4, 4), 4);
    return value;
}

// The line to a computer that a developer's console has. The game only sends text there: with the kernel's own call for text, or with
// printf, whose library opens the line, hands over a packet and asks until it is gone (src/lib/sdk/991111/sceTtyWrite.c). A console in a
// living room has nobody at the other end, and the game goes on all the same. Here the text goes into the log.
struct TextLine { // what the library keeps for the line; the call that opens it says where
    std::int32_t line, size, received, busy;
    Address packet; // 12 bytes, then the text
};
Address text_line;

void game_says(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    if (!text.empty())
        tell("The game says: %s", text.c_str());
}

std::int64_t debug_call(GameCall &c)
{
    enum : std::uint32_t { open = 1, close = 2, send = 3, ask = 4, print = 0x10 };
    constexpr std::uint32_t for_text = 0x210, head = 12;
    const auto *given = at<const std::uint32_t>(u(c, 1));
    switch (u(c, 0)) {
    case open:
        if ((given[0] & 0xFFFF) != for_text)
            return -1; // nobody answers
        text_line = given[1];
        return 1;
    case close:
        text_line = 0;
        return 1;
    case send: {
        if (!text_line)
            return -1;
        auto &line = *at<TextLine>(text_line);
        if (line.size > static_cast<std::int32_t>(head))
            game_says(std::string(at<const char>(line.packet + head), static_cast<std::size_t>(line.size) - head));
        line.size = line.busy = 0; // gone
        return 1;
    }
    case ask:
        return 1;
    case print:
        game_says(at<const char>(given[0]));
        return 1;
    default:
        return -1;
    }
}

// Three functions of the library that have a kernel call of their own inside (src/lib/sdk/991111/topThread.c). An interrupt handler
// cannot do these things to the thread that it has interrupted, so it leaves them to a thread of the library with priority 0: it
// writes them into a ring of 512 entries and gives a signal.
Address helper_thread = 0x006A1788, helper_semaphore = 0x00769B90, helper_ring = 0x00769B98;

std::int64_t ask_helper(std::uint8_t what, std::int32_t argument)
{
    if (!*at<const std::int32_t>(helper_thread))
        return -1;
    auto &next = *at<std::int32_t>(helper_ring + 4);
    const std::int32_t index = next & 511;
    next = index + 1;
    std::uint8_t *entry = at(helper_ring + 8 + static_cast<Address>(index) * 2);
    entry[0] = what;
    entry[1] = static_cast<std::uint8_t>(argument);
    kernel.signal_semaphore(*at<const std::int32_t>(helper_semaphore));
    return argument;
}

// What the player has set in the PS2's browser. Bits: 0 digital sound, 1-2 shape of the picture, 3 kind of colour signal, 4 not
// Japanese, 5-12 for PS1 games, 13-15 version, 16-20 language, 21-31 time zone in minutes.
std::uint32_t console_settings = 0x00012010; // 4:3, English, version 1, no distance from Greenwich
// The second part of it, which newer consoles have. Second byte: bit 4 summer time, 5 twelve hours in place of 24, 6-7 order of a date: 1 is the month first.
std::uint8_t more_settings[4] = {0, 0x60, 1, 1};

std::uint8_t *more_settings_at(std::uint32_t size, std::uint32_t offset)
{
    if (size > sizeof more_settings || offset > sizeof more_settings - size)
        throw std::runtime_error("asks for settings of the console that are not there");
    return more_settings + offset;
}

Address heap_end;

constexpr bool switches = true;

using Answer = std::int64_t (*)(GameCall &);
struct Door {
    Address address;
    const char *name;
    Answer answer = nullptr; // none: stops the game with the name
    bool may_switch = false; // threads
};

const Door doors[] = {
    {0x004356C0, "RFU000_FullReset"},
    {0x004356D0, "ResetEE"},
    {0x004356E0, "SetGsCrt", [](GameCall &c) -> std::int64_t { hardware.set_picture_mode({u(c, 0) != 0, u(c, 1), u(c, 2) != 0}); return 0; }},
    {0x004356F0, "RFU003"},
    {0x00435700, "_Exit", [](GameCall &c) -> std::int64_t { kernel.end(c, a(c, 0)); return 0; }},
    {0x00435710, "RFU005"},
    {0x00435720, "_LoadExecPS2"},
    {0x00435730, "_ExecPS2"},
    {0x00435740, "RFU008"},
    {0x00435750, "RFU009"},
    {0x00435760, "AddSbusIntcHandler"},
    {0x00435770, "RemoveSbusIntcHandler"},
    {0x00435780, "Interrupt2Iop"},
    {0x00435790, "SetVTLBRefillHandler"},
    {0x004357A0, "SetVCommonHandler"},
    {0x004357B0, "SetVInterruptHandler"},
    {0x004357C0, "AddIntcHandler", [](GameCall &c) -> std::int64_t { return kernel.add_handler(false, u(c, 0), u(c, 1), a(c, 2), 0); }},
    {0x004357D0, "AddIntcHandler2", [](GameCall &c) -> std::int64_t { return kernel.add_handler(false, u(c, 0), u(c, 1), a(c, 2), u(c, 3)); }},
    {0x004357E0, "RemoveIntcHandler", [](GameCall &c) -> std::int64_t { return kernel.remove_handler(false, u(c, 0), a(c, 1)); }},
    {0x004357F0, "AddDmacHandler", [](GameCall &c) -> std::int64_t { return kernel.add_handler(true, u(c, 0), u(c, 1), a(c, 2), 0); }},
    {0x00435800, "AddDmacHandler2", [](GameCall &c) -> std::int64_t { return kernel.add_handler(true, u(c, 0), u(c, 1), a(c, 2), u(c, 3)); }},
    {0x00435810, "RemoveDmacHandler", [](GameCall &c) -> std::int64_t { return kernel.remove_handler(true, u(c, 0), a(c, 1)); }},
    {0x00435820, "_EnableIntc", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(false, u(c, 0), true); }},
    {0x00435830, "_DisableIntc", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(false, u(c, 0), false); }},
    {0x00435840, "_EnableDmac", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(true, u(c, 0), true); }},
    {0x00435850, "_DisableDmac", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(true, u(c, 0), false); }},
    {0x00435860, "SetAlarm"},
    {0x00435870, "ReleaseAlarm"},
    {0x00435880, "_iEnableIntc", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(false, u(c, 0), true); }},
    {0x00435890, "_iDisableIntc", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(false, u(c, 0), false); }},
    {0x004358A0, "_iEnableDmac", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(true, u(c, 0), true); }},
    {0x004358B0, "_iDisableDmac", [](GameCall &c) -> std::int64_t { return hardware.allow_interrupt(true, u(c, 0), false); }},
    {0x004358C0, "iSetAlarm"},
    {0x004358D0, "iReleaseAlarm"},
    {0x004358E0, "CreateThread", [](GameCall &c) -> std::int64_t { return kernel.create_thread(u(c, 0)); }},
    {0x004358F0, "DeleteThread", [](GameCall &c) -> std::int64_t { return kernel.delete_thread(a(c, 0)); }},
    {0x00435900, "_StartThread", [](GameCall &c) -> std::int64_t { return kernel.start_thread(a(c, 0), c.integers[1]); }, switches},
    {0x00435910, "ExitThread", [](GameCall &) -> std::int64_t { kernel.exit_thread(false); return 0; }, switches},
    {0x00435920, "ExitDeleteThread", [](GameCall &) -> std::int64_t { kernel.exit_thread(true); return 0; }, switches},
    {0x00435930, "TerminateThread", [](GameCall &c) -> std::int64_t { return kernel.terminate_thread(a(c, 0)); }},
    {0x00435940, "iTerminateThread", [](GameCall &c) -> std::int64_t { return kernel.terminate_thread(a(c, 0)); }},
    {0x00435950, "DisableDispatchThread"},
    {0x00435960, "EnableDispatchThread"},
    {0x00435970, "ChangeThreadPriority", [](GameCall &c) -> std::int64_t { return kernel.change_priority(a(c, 0), a(c, 1)); }, switches},
    {0x00435980, "iChangeThreadPriority", [](GameCall &c) -> std::int64_t { return kernel.change_priority(a(c, 0), a(c, 1)); }},
    {0x00435990, "RotateThreadReadyQueue", [](GameCall &c) -> std::int64_t { return kernel.rotate_ready_queue(a(c, 0)); }, switches},
    {0x004359A0, "_iRotateThreadReadyQueue", [](GameCall &c) -> std::int64_t { return kernel.rotate_ready_queue(a(c, 0)); }},
    {0x004359B0, "ReleaseWaitThread", [](GameCall &c) -> std::int64_t { return kernel.release_wait(a(c, 0)); }, switches},
    {0x004359C0, "iReleaseWaitThread", [](GameCall &c) -> std::int64_t { return kernel.release_wait(a(c, 0)); }},
    {0x004359D0, "GetThreadId", [](GameCall &) -> std::int64_t { return kernel.current_thread(); }},
    {0x004359E0, "ReferThreadStatus", [](GameCall &c) -> std::int64_t { return kernel.refer_thread(a(c, 0), u(c, 1)); }},
    {0x004359F0, "iReferThreadStatus", [](GameCall &c) -> std::int64_t { return kernel.refer_thread(a(c, 0), u(c, 1)); }},
    {0x00435A00, "SleepThread", [](GameCall &) -> std::int64_t { return kernel.sleep_thread(); }, switches},
    {0x00435A10, "WakeupThread", [](GameCall &c) -> std::int64_t { return kernel.wake_thread(a(c, 0)); }, switches},
    {0x00435A20, "_iWakeupThread", [](GameCall &c) -> std::int64_t { return kernel.wake_thread(a(c, 0)); }},
    {0x00435A30, "CancelWakeupThread", [](GameCall &c) -> std::int64_t { return kernel.cancel_wakeups(a(c, 0)); }},
    {0x00435A40, "iCancelWakeupThread", [](GameCall &c) -> std::int64_t { return kernel.cancel_wakeups(a(c, 0)); }},
    {0x00435A50, "SuspendThread", [](GameCall &c) -> std::int64_t { return kernel.suspend_thread(a(c, 0)); }},
    {0x00435A60, "_iSuspendThread", [](GameCall &c) -> std::int64_t { return kernel.suspend_thread(a(c, 0)); }},
    {0x00435A70, "ResumeThread", [](GameCall &c) -> std::int64_t { return kernel.resume_thread(a(c, 0)); }, switches},
    {0x00435A80, "iResumeThread", [](GameCall &c) -> std::int64_t { return kernel.resume_thread(a(c, 0)); }},
    {0x00435A90, "JoinThread"},
    {0x00435AA0, "RFU060"},
    {0x00435AB0, "RFU061", [](GameCall &c) -> std::int64_t { heap_end = u(c, 0) + u(c, 1); return static_cast<std::int32_t>(heap_end); }},
    {0x00435AC0, "EndOfHeap", [](GameCall &) -> std::int64_t { return static_cast<std::int32_t>(heap_end); }},
    {0x00435AD0, "RFU063"},
    {0x00435AE0, "CreateSema", [](GameCall &c) -> std::int64_t { return kernel.create_semaphore(u(c, 0)); }},
    {0x00435AF0, "DeleteSema", [](GameCall &c) -> std::int64_t { return kernel.delete_semaphore(a(c, 0)); }, switches},
    {0x00435B00, "SignalSema", [](GameCall &c) -> std::int64_t { return kernel.signal_semaphore(a(c, 0)); }, switches},
    {0x00435B10, "iSignalSema", [](GameCall &c) -> std::int64_t { return kernel.signal_semaphore(a(c, 0)); }},
    {0x00435B20, "WaitSema", [](GameCall &c) -> std::int64_t { return kernel.wait_semaphore(a(c, 0)); }, switches},
    {0x00435B30, "PollSema", [](GameCall &c) -> std::int64_t { return kernel.poll_semaphore(a(c, 0)); }},
    {0x00435B40, "iPollSema", [](GameCall &c) -> std::int64_t { return kernel.poll_semaphore(a(c, 0)); }},
    {0x00435B50, "ReferSemaStatus", [](GameCall &c) -> std::int64_t { return kernel.refer_semaphore(a(c, 0), u(c, 1)); }},
    {0x00435B60, "iReferSemaStatus", [](GameCall &c) -> std::int64_t { return kernel.refer_semaphore(a(c, 0), u(c, 1)); }},
    {0x00435B70, "RFU073"},
    {0x00435B80, "SetOsdConfigParam", [](GameCall &c) -> std::int64_t { console_settings = *at<const std::uint32_t>(u(c, 0)); return 0; }},
    {0x00435B90, "GetOsdConfigParam", [](GameCall &c) -> std::int64_t { *at<std::uint32_t>(u(c, 0)) = console_settings; return 0; }},
    {0x00435BA0, "GetGsHParam"},
    {0x00435BB0, "GetGsVParam"},
    {0x00435BC0, "SetGsHParam"},
    {0x00435BD0, "SetGsVParam"},
    {0x00435C80, "RFU090_iReferEventFlagStatus"},
    {0x00435C90, "RFU091", get_call},
    {0x00435CA0, "EnableIntcHandler"},
    {0x00435CC0, "DisableIntcHandler"},
    {0x00435CE0, "EnableDmacHandler"},
    {0x00435D00, "DisableDmacHandler"},
    {0x00435D60, "FlushCache", nothing}, // there is no cache
    {0x00435D90, "iFlushCache", nothing},
    {0x00435DE0, "SetOsdConfigParam2", [](GameCall &c) -> std::int64_t { std::memcpy(more_settings_at(u(c, 1), u(c, 2)), at(u(c, 0)), u(c, 1)); return 0; }},
    {0x00435DF0, "GetOsdConfigParam2", [](GameCall &c) -> std::int64_t { std::memcpy(at(u(c, 0)), more_settings_at(u(c, 1), u(c, 2)), u(c, 1)); return 0; }},
    {0x00435DB0, "sceSifStopDma", [](GameCall &) -> std::int64_t { sif.stop_receiving(); return 0; }},
    {0x00435E00, "GsGetIMR", [](GameCall &) -> std::int64_t { return static_cast<std::int64_t>(hardware.mask_of_graphics()); }},
    {0x00435E10, "iGsGetIMR", [](GameCall &) -> std::int64_t { return static_cast<std::int64_t>(hardware.mask_of_graphics()); }},
    {0x00435E20, "GsPutIMR", [](GameCall &c) -> std::int64_t {
         const auto before = static_cast<std::int64_t>(hardware.mask_of_graphics());
         hardware.mask_graphics(c.integers[0]);
         return before;
     }},
    {0x00435E60, "RFU116", set_call},
    {0x00435E80, "sceSifDmaStat", [](GameCall &) -> std::int64_t { return -1; }}, // finished: a transfer is carried out at once
    {0x00435E90, "isceSifDmaStat", [](GameCall &) -> std::int64_t { return -1; }},
    {0x00435EA0, "sceSifSetDma", [](GameCall &c) -> std::int64_t { return sif.start_transfers(u(c, 0), a(c, 1)); }},
    {0x00435EB0, "isceSifSetDma", [](GameCall &c) -> std::int64_t { return sif.start_transfers(u(c, 0), a(c, 1)); }},
    {0x00435EC0, "sceSifSetDChain", [](GameCall &) -> std::int64_t { sif.receive(); return 0; }},
    {0x00435ED0, "isceSifSetDChain", [](GameCall &) -> std::int64_t { sif.receive(); return 0; }},
    {0x00435EE0, "sceSifSetReg", [](GameCall &c) -> std::int64_t { sif.set_register(u(c, 0), u(c, 1)); return a(c, 1); }},
    {0x00435EF0, "sceSifGetReg", [](GameCall &c) -> std::int64_t { return static_cast<std::int32_t>(sif.get_register(u(c, 0))); }},
    {0x00435F10, "Deci2Call", debug_call},
    {0x00435F30, "MachineType"},
    {0x00435F40, "GetMemorySize", [](GameCall &) -> std::int64_t { return ram.end; }},
    // The same calls once more, under names of their own in the library's start-up code
    {0x0043F408, "Copy", copy_words},          {0x0043FC78, "Copy", copy_words},          {0x0043FEC0, "Copy", copy_words},
    {0x00440030, "Copy", copy_words},          {0x004402E0, "Copy", copy_words},          {0x0043F450, "GetEntryAddress", get_call},
    {0x0043FF08, "GetEntryAddress", get_call}, {0x00440328, "GetEntryAddress", get_call}, {0x0043F460, "setup", set_call},
    {0x0043FE48, "setup", set_call},           {0x0043FEB0, "setup", set_call},           {0x00440070, "setup", set_call},
    {0x004402D0, "setup", set_call},           {0x0043FD00, "FindAddress", find_word},
    // What the library does before a program ends: it gives the next program the usual map of memory, with instructions that are not there here. Without this
    // door the end of the game would stop on the way, and nobody would hear why it has ended.
    {0x00440198, "TerminateLibrary", nothing},
    // There is no cache
    {0x00436330, "_sceSDC", nothing},      {0x004363D8, "SyncDCache", nothing},     {0x00436458, "iSyncDCache", nothing},
    {0x00436470, "_sceIDC", nothing},      {0x00436518, "InvalidDCache", nothing},  {0x00436598, "iInvalidDCache", nothing},
    {0x00438FF0, "sceSifWriteBackDCache", nothing}, // assembly in the original
    {0x004369A8, "iWakeupThread", [](GameCall &c) -> std::int64_t {
         return a(c, 0) == kernel.current_thread() ? ask_helper(0, a(c, 0)) : kernel.wake_thread(a(c, 0));
     }},
    {0x00436A40, "iRotateThreadReadyQueue", [](GameCall &c) -> std::int64_t {
         return u(c, 0) >= Kernel::priority_count ? -1 : ask_helper(1, a(c, 0));
     }},
    {0x00436AC0, "iSuspendThread", [](GameCall &c) -> std::int64_t {
         return a(c, 0) == kernel.current_thread() ? ask_helper(2, a(c, 0)) : kernel.suspend_thread(a(c, 0));
     }},
    // Written for the registers of the PS2's processor: the write to a register of timer 2, in a mode that no interrupt can disturb
    {0x00440410, "SetT2", [](GameCall &c) -> std::int64_t { hardware.write(u(c, 0) & 0x1FFFFFFF, &c.integers[1], 4); return 0; }},
};

// Assembly in the original. The buffer has 208 bytes on the PS2, so there is room for the registers of this processor. Lua uses them for
// its errors.
std::int64_t set_jump(GameCall &c)
{
    static_assert(sizeof(Return) <= 0xD0);
    *at<Return>(u(c, 0)) = return_of(c);
    return 0;
}

Address reset_commands = 0x0069E280; // two quadwords in the data of the library

// Functions that use registers which this program does not have
const Door functions[] = {
    {0x0042B920, "setjmp", set_jump},
    // Both bring a unit and its way to memory into the state after a reset. The first unit has never left it.
    {0x00406C08, "sceVpu0Reset", [](GameCall &) -> std::int64_t { return 0; }},
    {0x00403DB0, "sceGsResetPath", [](GameCall &) -> std::int64_t {
         graphics.write_list({at<const std::uint8_t>(reset_commands), 16});
         graphics.write_list({at<const std::uint8_t>(reset_commands + 16), 16});
         return 0;
     }},
};

constexpr Address american_long_jump = 0x0042B978; // void longjmp(jmp_buf, int): setjmp returns once more, never with 0
Address long_jump = american_long_jump;

Address first_door;
std::vector<const Door *> by_address; // from the first door on, one for every 8 bytes
std::map<Address, const Door *> functions_here;

void answer(GameCall &call)
{
    const Address where = call.address();
    if (where == long_jump) {
        console_time.spend(call_time);
        return go_on_from(call, *at<const Return>(u(call, 0)), a(call, 1) ? static_cast<std::uint64_t>(a(call, 1)) : 1);
    }
    const auto function = functions_here.find(where);
    const Door &door = function == functions_here.end() ? *by_address[(where - first_door) / 8] : *function->second;
    remember(door.name, call.integers[0], call.integers[1], call.integers[2], call.integers[3]);
    console_time.spend(call_time);
    if (!door.answer)
        return stop_game(call, Fault::Kind::missing_piece, std::string("needs ") + door.name + ", a kernel call that is not there yet");
    // The kernel has a second function for handlers, or none. The first one would change threads in the middle of an interrupt.
    if (door.may_switch && kernel.in_interrupt())
        return stop_game(call, Fault::Kind::service, std::string("calls ") + door.name + " in an interrupt handler, where it is not possible");
    call.rax = static_cast<std::uint64_t>(door.answer(call));
    if (call.next != GameCall::leave_game)
        kernel.go_on(call, door.may_switch);
}

} // namespace

void answer_kernel_calls(const GameMap &map, Jumps &jumps)
{
    kernel_bytes.assign(kernel_memory.size(), 0);
    text_line = 0;
    for (Address *const place : {&helper_thread, &helper_semaphore, &helper_ring, &reset_commands, &long_jump})
        *place = map.places.here(*place);
    first_door = map.places.here(doors[0].address);
    for (const Door &door : doors) {
        const Address here = map.places.here(door.address);
        if (!map.find(here))
            continue; // a test has fewer functions
        const std::size_t index = (here - first_door) / 8;
        if (by_address.size() <= index)
            by_address.resize(index + 1);
        by_address[index] = &door;
        jumps.answer(here, answer);
    }
    for (const Door &door : functions)
        if (const Address here = map.places.here(door.address); map.find(here)) {
            functions_here[here] = &door;
            jumps.answer(here, answer);
        }
    if (map.find(long_jump))
        jumps.answer(long_jump, answer);
}

std::vector<Address> closed_for_mods()
{
    constexpr Address call_destructors = 0x00100000, destroy = 0x00628234; // they run around the whole program
    constexpr Address loop_that_waits = 0x004388F8;                        // sceSifGetSreg
    std::vector<Address> all{american_long_jump, call_destructors, destroy, loop_that_waits};
    for (const Door &door : doors)
        all.push_back(door.address);
    for (const Door &door : functions)
        all.push_back(door.address);
    std::sort(all.begin(), all.end());
    return all;
}

} // namespace ae3
