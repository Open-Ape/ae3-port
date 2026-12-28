#pragma once
// Runs one recorded call on the compiled function and compares everything that the recording holds: the calls with their
// order and arguments, the result, and the memory, byte by byte.
//
// What cannot be compared: the function's own stack frame lies elsewhere here and looks different. Pointers into it are the
// same if they belong to the same variable; what a variable held at the moment of a call is not in the recording. See
// README.md for what follows from that.
#include "faults.h"
#include "image.h"
#include "recording.h"
#include "signature.h"

#include <array>
#include <map>
#include <span>
#include <string>

namespace board {

struct Outcome {
    enum class Kind { same, different, not_run };
    Kind kind = Kind::same;
    std::string cause;  // without addresses and values, for counting
    std::string detail; // the first difference, or why it does not run
    std::uint32_t calls = 0;     // recorded calls that were compared
    std::uint32_t inlined = 0;   // functions that it calls here, while the original had their code inside
    std::uint32_t helpers = 0;   // recorded calls of helpers of the old compiler that were passed over
    bool null_pointers = false;  // used a null pointer
    bool passed_locals = false;  // gave the address of a variable of its own to another function
    bool partly = false;         // the same, but not compared completely; cause and detail say what is missing
    bool with_callees = false;   // the same only together with the compiled callees; detail says what was different alone
};

// A counter that something else moves on while a call runs, and the function that counts there: an interrupt's, or 0 if it is the
// second processor. Such a counter may be higher in the recording, but not if that function belongs to what is replayed.
struct Counter {
    Address at, by;
};
std::span<const Counter> counters_of_the_game();

// Functions that the old compiler called on its own, by their addresses, because names change
std::span<const Address> helpers_of_the_game();

struct Mode {
    bool run_callees = false; // a call goes on in the compiled function; otherwise the recording answers it
    bool nearest = false;     // round to nearest like a PC, for recordings whose floats were calculated that way
    std::span<const Counter> counters = counters_of_the_game();
    std::span<const Address> helpers = helpers_of_the_game();
};

class Board {
public:
    Board(const ae3::GameMap &map, const Store &store, Mode mode);
    // What a variable held when a function passed its address is not in the recording, and of what a callee writes into a variable it
    // has only the bytes that changed. So such a function is replayed a second time with the compiled callees, which use the
    // content and write all of it. Each of them has to do what the recording says. If that gives the same, the comparison is
    // complete, and a difference before was the recording's.
    Outcome run(const Recording &recording);

    static void called_by_game(ae3::GameCall &call); // for ae3::Jumps::watch, at the PS2 address of every function

private:
    struct Body { // code that belongs to the function: its own, and functions that it ends with a direct jump to
        const ae3::Function *function;
        Address end; // of the original code
    };
    struct Data { // variables of the image, and what they hold at the start
        Address start;
        std::vector<std::uint8_t> bytes;
    };
    struct Pair { // the same variable of the function on both stacks
        Address recorded, here;
    };

    void called(ae3::GameCall &call);
    Outcome replay(const Recording &r);
    void load(const Recording &r);
    void fill_places(const Recording &r, const Signature &s, ae3::Registers &registers, std::uint64_t *stack) const;
    void fill_by_type(const Recording &r, const Signature &s, ae3::Registers &registers, std::uint64_t *stack) const;
    using VectorUnit = std::array<std::uint8_t, 720>; // ee_state, game/ee/ee_state.h
    static VectorUnit vector_unit(const Registers &r);
    void change_vector_unit(const Call &c);
    void check_vector_unit();
    void check_image();
    void check_kernel();
    void answer(ae3::GameCall &call, const Call &c, const Signature &s);
    void start_frame(const Recording &r);
    void fill_variables(const Call &c);
    void apply(const Call &c);
    void run_callee(ae3::GameCall &call, const Call &c, const Signature &s, const ae3::Function &callee);
    void check_elsewhere(const Call &c, const ae3::Function &callee);
    void check_arguments(const ae3::GameCall &call, const Call &c, const Signature &s, const ae3::Function &callee);
    void check_variable_arguments(const ae3::GameCall &call, const Call &c, const Signature &s);
    bool scans(Address target) const;
    void check_result(const ae3::Registers &registers, const Signature &s);
    void check_memory();
    void take_fault();
    bool same(Kind kind, Quad here, Quad recorded);
    bool same_pointer(Address here, Address recorded);
    bool by_interrupt(Address where, std::uint32_t here, std::uint32_t recorded) const;
    bool own_here(Address a) const { return a >= low_here_ && a < top_here_; } // on the function's own stack
    bool own_recorded(Address a) const { return a >= low_recorded_ && a < recording_->stack; }
    const Pair *variable(Address recorded) const;
    Address here_from(Address recorded) const; // the same place in a variable on this stack, or 0
    bool jumps_to(Address target) const;
    std::uint32_t original(Address address) const;
    bool expect(Address target);
    bool is_helper(Address target) const;
    bool only_helpers_left() const;
    Address code_end(const ae3::Function &f) const;
    Address frame_start(const Recording &r) const;
    void decide(Outcome::Kind kind, std::string cause, std::string detail);
    void decide_partly(std::string cause, std::string detail);
    std::string reason(Kind kind, Quad here, Quad recorded, const char *otherwise) const;
    std::string name(Address address) const;

    const ae3::GameMap &map_;
    const Store &store_;
    const Mode mode_;
    bool run_callees_ = false;      // in this replay
    ae3::GameStack &stack_;
    const Address top_here_;        // the end of its frames
    std::uint8_t *state_ = nullptr; // ee_state in the image
    VectorUnit given_{};            // what the recording has put there so far; everything else in it is the function's own work
    std::vector<Data> image_data_;  // ee_state is among them
    std::uint32_t first_page_;      // the first one behind the jumps
    std::vector<std::uint32_t> loaded_; // which block each page of memory holds, or none
    std::map<Address, Signature> signatures_;

    // The replay that is running
    const Recording *recording_ = nullptr;
    Outcome outcome_;
    bool decided_ = false;
    std::size_t next_ = 0;            // the recorded call that is expected
    std::vector<Body> body_;
    std::vector<Pair> pairs_;
    std::vector<Pair> passed_;        // those that the call at hand passes
    Address frame_start_ = 0;         // lowest address of the stack that the recording used
    Address frame_low_ = 0;           // lowest address of the function's own frame
    std::vector<std::uint8_t> frame_now_, frame_end_; // that frame
    Address low_here_ = 0, low_recorded_ = 0; // the frames start here, for the call at hand
    std::string inlined_;             // the first function that was taken for inlined
    bool other_place_ = false;        // the call at hand gets a structure at another place than in the recording
    std::vector<Pair> elsewhere_;     // these places
    bool in_callee_ = false;          // a compiled callee is running
    std::uint32_t variable_size_ = 64; // how far a variable reaches at most, see fill_variables()
};

// Starts the watch for replays that do not end. Call once, from the thread that runs the replays. Returns the thread that watches.
void *watch_time(std::uint32_t milliseconds = 5000);

} // namespace board
