// What the original did in a recorded session: every access to the sound chip with its time and the thread it came from,
// every call of the driver with its answer, and the finished samples. Taken from the interpreter while it repeats the
// recording (recorder/iop_replay.h).
#pragma once

#include "iop_replay.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace session {

using replay::Bytes;

// Where in the original an access came from. The order within one of these is fixed by its program; the order between
// them is a matter of time.
enum class Thread : std::uint8_t {
    call,      // executes the commands of an RPC call
    transfers, // works off the transfer queue
    interrupt, // the end of a DMA transfer
    stranger,  // another module of the game
};
inline constexpr const char* thread_names[] = {"call", "transfers", "interrupt", "stranger"};

struct Access {
    // `point` is no access: a place in the program of a call where an interrupt before or after makes a difference,
    // the counterpart of Machine::interruption_point.
    enum Kind : std::uint8_t { read, write, send, receive, point };
    std::uint64_t cycle;
    std::uint32_t place; // register offset; for transfers the core
    std::uint32_t value; // for transfers the number of the data in `Session::data`
    Kind kind;
    Thread thread;
};
inline constexpr const char* kind_names[] = {"read", "write", "send", "receive", "point"};

struct Transfer {
    std::uint32_t source = 0; // address in IOP memory
    Bytes data;
};

// Variables of the original that say how far its threads are. They are read between two steps of the interpreter and
// decide only when our threads run, never what they do.
struct Progress {
    std::uint32_t jobs_done, transfer_state, stream_state, stream_jobs_done, stream_jobs_ordered;
};

struct Call {
    std::uint64_t cycle = 0, end_cycle = 0;
    std::size_t first = 0, last = 0; // accesses that happened during the call: [first, last)
    std::uint32_t function = 0;
    std::uint32_t wanted = 0; // size of the answer the engine asked for
    Bytes commands;
    Bytes answer;
    Progress before{};
    // Data the call took from a stream buffer. Other modules fill those, so the recording does not show the writes.
    std::optional<Transfer> stream_data;
};

struct MemoryWrite {
    std::size_t call;   // happened before the call with this number
    std::size_t access; // and before the access with this number
    std::uint32_t address;
    Bytes data;
};

struct Session {
    std::vector<Access> accesses;
    std::vector<Transfer> data;
    std::vector<Call> calls;
    std::vector<MemoryWrite> writes;
    std::vector<std::int16_t> samples;
    std::uint64_t end_cycle = 0;
    bool complete = false; // the recording was played to its last record
    replay::Player::Counts counts;
    std::map<std::string, std::uint32_t> modules; // where each was loaded
};

[[nodiscard]] Session play(const std::string& recording);

} // namespace session
