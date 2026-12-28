#pragma once
// The crossing between the two worlds of the program.
//
//   Windows code   Windows calling convention, stack of its thread, normal float mode
//   game code      Linux calling convention, a stack in 0x05000000, truncating float mode without denormals
//
// Every change goes through call.S: call_game() leads into the game, an entry point leads out of it. Both can be nested: the
// function behind an entry point may call the game again. It runs on the stack of the Windows side, at the place where
// call_game() left it, so it can call anything in Windows. A C++ exception that leaves it ends the call into the game with a report.
//
// Windows keeps the limits of the current stack in the thread's information block and checks them. They always describe the
// stack that is in use.
#include "memory.h"

#include <initializer_list>

namespace ae3 {

struct alignas(16) Vector {
    std::uint32_t lane[4];
};

// What stands directly above a game stack. The offsets are used in call.S.
struct alignas(16) GameStack {
    std::uint64_t host_sp;                 // where the Windows side stopped
    std::uint64_t host_base, host_limit, host_bottom; // its stack, as Windows describes it
    std::uint64_t game_sp;                 // where the next call into the game starts
    std::uint64_t bottom;                  // lowest address that game code may use
    std::uint32_t host_mxcsr, game_mxcsr;
    std::uint64_t limit;                   // lowest address of all, with the reserve for exceptions
    Address function;                      // what the innermost call_game() was asked for
};

// A stack in stack_range. The page below it raises an exception when it is touched, so that a full stack is noticed; then
// guard_stack() makes it ready for the next time. Below that page lies some room, because Windows puts an exception on the
// stack that is in use. A function with a frame of more than 4 KB has to touch every page of it (-fstack-clash-protection), or
// it can jump over the guard.
inline constexpr std::uint32_t stack_guard = 0x1000, stack_reserve = 0xF000;
GameStack &make_stack(std::uint32_t size);
void guard_stack(const GameStack &stack);

// The registers of a call into the game, and of its result. The offsets are used in call.S.
struct Registers {
    std::uint64_t integers[6]{}; // rdi rsi rdx rcx r8 r9
    Vector vectors[8]{};         // xmm0 to xmm7
    const std::uint64_t *stack{}; // what does not fit into registers, 8 bytes each
    std::uint64_t stack_count{};
    std::uint64_t function{};
    std::uint64_t left{};        // 1: the call did not return, it was left
    std::uint64_t rax{}, rdx{};
    Vector xmm0{}, xmm1{};
    std::uint64_t leftover{};    // what all other registers hold at the start; a function that uses one has a mistake
};

// Calls the function of the game at this address. False: the call was left, by leave() or because of a fault that the fault
// handler has dealt with (faults.h).
bool call_game(Address function, Registers &registers, GameStack &stack);

// A call from the game. It lies on the game's stack. The offsets are used in call.S.
struct GameCall {
    static constexpr std::uint64_t go_back = 0, leave_game = 1;

    std::uint64_t integers[6]; // as in Registers
    Vector vectors[8];
    std::uint64_t rax, rdx;    // results, 0 if the entry does not set them
    Vector xmm0, xmm1;
    std::uint64_t next;        // go_back, leave_game, or the address of game code that takes over with the same arguments
    std::uint64_t outer_sp;    // the rest until slot is private to call.S
    GameStack *game_stack;
    std::uint64_t rbx;
    std::uint32_t mxcsr, vector_count;
    std::uint64_t leftover;    // what the other registers hold afterwards; a function that uses one has a mistake. 0 unless set
    std::uint64_t rbp, r12, r13, r14, r15, unused; // with rbx: what a function has to keep for its caller
    std::uint64_t slot;        // behind the 5 bytes that led here
    std::uint64_t return_address;
    std::uint64_t stack[1];    // arguments beyond the registers

    Address address() const { return static_cast<Address>(slot) - 5; } // which entry point or watched function was called
    void leave() { next = leave_game; }
};

using Entry = void (*)(GameCall &);

// The way out of the game that is being answered at this moment. Null while game code runs, and on every other thread.
const GameCall *call_in_progress();

// For threads. The function behind an entry point can say that another call goes on instead of its own, which then waits where it
// is. continue_with(call) is meant for calls that came out of the game in this way, or for one made by prepare_call().
void continue_with(GameCall &call);

// For setjmp and longjmp: what a function of the game needs to go on behind a call. go_on_from() returns there once more, with this result;
// the present call and everything above that place on the stack is given up.
struct Return {
    std::uint64_t rbx, rbp, r12, r13, r14, r15, sp, place;
};
Return return_of(const GameCall &call);
void go_on_from(GameCall &call, const Return &where, std::uint64_t result);

// Makes a call to the function of the game on a stack that is not in use, to be started by continue_with(). When the function
// returns, the entry point `back` is next; it finds the result of the function in return_address.
GameCall &prepare_call(GameStack &stack, Address function, std::initializer_list<std::uint64_t> arguments, Address back);

// What game code had in its registers when it was interrupted between two instructions. The offsets are used in call.S.
struct Interrupted {
    std::uint64_t rax, rcx, rdx, rbx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15, flags;
    std::uint64_t rip; // where it goes on
};

// Makes an entry point that game code can call or jump to, and returns its address. The first one lies at the start of
// entry_range: it is the one that missing pieces of the game image jump to. There is room for 7,936, then it throws.
Address add_entry(Entry function);
inline constexpr Address return_door = 8; // behind an entry point: where a function returns to it. A return leaves the stack 8 bytes further than a call

// What game code does at an address of its own. These write 5 bytes, so the pages must be writable. At the functions of the game only jumps.h does
// that.
void write_jump(Address where, Address to);
void write_watch(Address where, Entry function); // the entry gets address() == where

} // namespace ae3
