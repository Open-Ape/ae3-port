#pragma once
// What the game sees of the PS2's second processor (the IOP): 2 MB of memory, services that are called by number, commands in
// both directions, and time. The runtime owns the main processor's side (the sceSif... functions). services/ owns this one:
// disc and files, memory cards, pads, sound, memory and modules.
//
// Everything happens on the thread that runs the game, and nothing here waits. A call that needs time is started here and finished
// later, when the clock has gone far enough. So a run can be repeated exactly.
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ae3 {

class SecondProcessor {
public:
    static constexpr std::uint32_t memory_size = 2 * 1024 * 1024;
    static constexpr std::uint64_t cycles_per_second = 36'864'000;

    virtual ~SecondProcessor() = default;

    // Transfers of the main processor (sceSifSetDma, sceSifGetOtherData) copy from and to this directly.
    virtual std::span<std::uint8_t> memory() = 0;

    // Time goes on to this cycle. What is due until then happens, in its order.
    virtual void run_to(std::uint64_t cycle) = 0;

    // The next cycle at which something happens by itself, or ~0. While the game waits, the runtime can go there at once.
    virtual std::uint64_t next_event() const = 0;

    // A service by its number, like 0x80000006 for modules. It exists once the module that offers it has been loaded; until then
    // the game asks again and again.
    virtual bool offers(std::uint32_t server) const = 0;

    // Starts a call and gives it a number of its own. The answer comes as an event: at once at the earliest, after the time that
    // the disc or the card needs otherwise.
    virtual std::uint32_t call(std::uint32_t server, std::uint32_t function, std::span<const std::uint8_t> sent, std::uint32_t answer_size) = 0;

    // sceSifSendCmd: the number of the command and the packet behind its header of 16 bytes.
    virtual void command(std::uint32_t number, std::span<const std::uint8_t> packet) = 0;
    // The same with data for the second processor: it has been copied to `data` in memory() before, `size` bytes.
    virtual void command_with_data(std::uint32_t number, std::span<const std::uint8_t> packet, std::uint32_t data, std::uint32_t size)
    {
        (void)data, (void)size;
        command(number, packet);
    }

    struct Event {
        enum class Kind {
            answer, // the call `number` is finished; data is what it gives back
            copy,   // data goes to `address` of the main memory
            command // a command for the main processor: `number`, and data is the packet behind the header
        };
        Kind kind;
        std::uint64_t cycle;       // when it happened
        std::uint32_t number = 0, address = 0;
        std::vector<std::uint8_t> data;
    };
    // What has happened for the main processor since the last time, in its order.
    virtual std::vector<Event> take_events() = 0;

    // sceSifRebootIop: forgets modules and services, keeps nothing in memory.
    virtual void restart(const std::string &image) = 0;

    // The sound since the last time: 48,000 pairs of left and right in a second.
    virtual std::vector<std::int16_t> take_sound() = 0;
};

struct Pad {
    bool connected = false;
    std::uint16_t buttons = 0;       // a pressed button is a set bit: Select L3 R3 Start, Up Right Down Left, L2 R2 L1 R1, Triangle Circle Cross Square
    std::uint8_t sticks[4]{128, 128, 128, 128}; // right x y, left x y, as the pad sends them
    std::uint8_t pressure[12]{};     // Right Left Up Down, Triangle Circle Cross Square, L1 R1 L2 R2
};

struct DateTime {
    int year, month, day, hour, minute, second;
};

// The world outside, as the services see it. The program gives them the real one; a test gives them a recorded one.
class Outside {
public:
    virtual ~Outside() = default;

    virtual std::uint32_t disc_sectors() = 0;
    virtual bool read_disc(std::uint32_t sector, std::uint32_t count, std::uint8_t *to) = 0; // 2,048 bytes each
    // The console's drive begins to read these. read_disc() asks for them when it would have them. A drive of this computer has that time to get to their place.
    virtual void disc_read_begins(std::uint32_t sector, std::uint32_t count) { (void)sector, (void)count; }

    virtual Pad pad(unsigned port) = 0; // 0 and 1
    virtual void rumble(unsigned port, bool small, std::uint8_t large) = 0;

    // Files that lie over the archive of the disc: those of mods. The services ask here before they look into the table of the disc. Without mods there are
    // none, and everything is as on the disc alone.
    struct AddedFile {
        std::int32_t handle;        // from first_added_handle on, where the table of the disc never gets
        std::uint32_t sector, size; // read_disc() has its contents from this sector on; the size is in bytes
    };
    static constexpr std::int32_t first_added_handle = 0x40000;
    virtual std::optional<AddedFile> added_file(std::string_view path) // the whole path without a slash in front: debug/us/etc/charselect/ui.pck.sz
    {
        (void)path;
        return {};
    }
    virtual std::optional<AddedFile> added_file(std::int32_t handle)
    {
        (void)handle;
        return {};
    }
    virtual std::string_view added_name(std::int32_t handle) // its path, as above. Empty: there is none with this handle
    {
        (void)handle;
        return {};
    }
    // The handles of the files in this directory of the archive that the disc does not have, for a program that lists it. Files of the disc keep their place.
    // `directory` has no slash at either end: debug/us/stage/my_area. If the disc does not have it at all, these are all its files.
    virtual std::span<const std::int32_t> added_in(std::string_view directory)
    {
        (void)directory;
        return {};
    }

    // Main memory of the game, for services that fetch data themselves (what is written to a memory card). False: not there.
    virtual bool read_main(std::uint32_t address, std::span<std::uint8_t> to)
    {
        (void)address, (void)to;
        return false;
    }

    // The services are about to read or write files of the computer, and are done with it. A drive can need long for that: seconds to start, minutes in a network
    // that is away. The console would wait as long.
    virtual void waits_for_files(bool begins) { (void)begins; }
    virtual void note(const std::string &line) { (void)line; } // for the log

    virtual DateTime now() = 0; // the console's clock, Japanese time as in the PS2
    virtual std::string card_folder(unsigned slot) = 0; // where the saves of a memory card lie; empty: no card
    // Another folder is usually another card. True: it is the same one, which has moved.
    virtual bool is_same_card(const std::string &before, const std::string &now)
    {
        (void)before, (void)now;
        return false;
    }
    virtual void card_written(unsigned slot) { (void)slot; } // its folder has just been brought up to date
};

std::unique_ptr<SecondProcessor> make_second_processor(Outside &outside); // services/

} // namespace ae3
