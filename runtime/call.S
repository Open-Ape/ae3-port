// The crossing between Windows code and game code. call.h explains it and declares the structures.
//
// The Linux convention lets a function destroy rdi, rsi and all vector registers; the Windows convention does not. Both keep
// rbx, rbp and r12 to r15. So only the way into the game has to save anything for the other side.

.intel_syntax noprefix

// The stack that is in use, in the thread's information block
#define BASE   gs:[0x08]
#define LIMIT  gs:[0x10]
#define BOTTOM gs:[0x1478]

// struct GameStack
#define HOST_SP     0
#define HOST_BASE   8
#define HOST_LIMIT  16
#define HOST_BOTTOM 24
#define GAME_SP     32
#define GAME_BOTTOM 40
#define HOST_MXCSR  48
#define GAME_MXCSR  52
#define GAME_LIMIT  56

// struct Registers
#define R_STACK    176
#define R_COUNT    184
#define R_FUNCTION 192
#define R_LEFT     200
#define R_RAX      208
#define R_RDX      216
#define R_XMM0     224
#define R_XMM1     240
#define R_LEFTOVER 256

// struct GameCall
#define C_RAX      176
#define C_RDX      184
#define C_XMM0     192
#define C_XMM1     208
#define C_NEXT     224
#define C_OUTER    232
#define C_HEADER   240
#define C_RBX      248
#define C_MXCSR    256
#define C_COUNT    260
#define C_LEFTOVER 264
#define C_RBP      272
#define C_R12      280
#define C_R13      288
#define C_R14      296
#define C_R15      304
#define C_SLOT     320

// What enter_game keeps on the Windows stack: xmm6 to xmm15, then the fields of GameStack that belong to the call before
#define S_OLD       160
#define S_REGISTERS 208
#define S_SIZE      216

.text

// void ae3_enter_game(Registers *rcx, GameStack *rdx)
.globl ae3_enter_game
.p2align 4
ae3_enter_game:
    push rbp
    push rbx
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    sub rsp, S_SIZE
    movaps [rsp], xmm6
    movaps [rsp + 16], xmm7
    movaps [rsp + 32], xmm8
    movaps [rsp + 48], xmm9
    movaps [rsp + 64], xmm10
    movaps [rsp + 80], xmm11
    movaps [rsp + 96], xmm12
    movaps [rsp + 112], xmm13
    movaps [rsp + 128], xmm14
    movaps [rsp + 144], xmm15
    mov rax, [rdx + HOST_SP]
    mov [rsp + S_OLD], rax
    mov rax, [rdx + HOST_BASE]
    mov [rsp + S_OLD + 8], rax
    mov rax, [rdx + HOST_LIMIT]
    mov [rsp + S_OLD + 16], rax
    mov rax, [rdx + HOST_BOTTOM]
    mov [rsp + S_OLD + 24], rax
    mov eax, [rdx + HOST_MXCSR]
    mov [rsp + S_OLD + 32], rax
    mov [rsp + S_REGISTERS], rcx

    mov [rdx + HOST_SP], rsp
    mov rax, BASE
    mov [rdx + HOST_BASE], rax
    mov rax, LIMIT
    mov [rdx + HOST_LIMIT], rax
    mov rax, BOTTOM
    mov [rdx + HOST_BOTTOM], rax
    stmxcsr [rdx + HOST_MXCSR]

    // Windows delivers an exception only if the stack pointer is above LIMIT. Below BOTTOM, it leaves guard pages to us.
    mov BASE, rdx
    mov rax, [rdx + GAME_LIMIT]
    mov LIMIT, rax
    mov rax, [rdx + GAME_BOTTOM]
    mov BOTTOM, rax
    mov rsp, [rdx + GAME_SP]
    ldmxcsr [rdx + GAME_MXCSR]
    mov r10, rcx

    // The arguments that lie on the stack; it stays aligned to 16 bytes
    mov rcx, [r10 + R_COUNT]
    mov rsi, [r10 + R_STACK]
    lea rax, [rcx * 8 + 15]
    and rax, -16
    sub rsp, rax
    mov rdi, rsp
    cld
    rep movsq

    movaps xmm0, [r10 + 48]
    movaps xmm1, [r10 + 64]
    movaps xmm2, [r10 + 80]
    movaps xmm3, [r10 + 96]
    movaps xmm4, [r10 + 112]
    movaps xmm5, [r10 + 128]
    movaps xmm6, [r10 + 144]
    movaps xmm7, [r10 + 160]
    mov rdi, [r10]
    mov rsi, [r10 + 8]
    mov rdx, [r10 + 16]
    mov rcx, [r10 + 24]
    mov r8, [r10 + 32]
    mov r9, [r10 + 40]
    mov eax, 8 // a function with variable arguments asks here how many vector registers are used
    // As on the way back from an entry point: nothing of the Windows side may stay in a register
    movddup xmm8, qword ptr [r10 + R_LEFTOVER]
    .irp n, 9, 10, 11, 12, 13, 14, 15
    movaps xmm\n, xmm8
    .endr
    mov r11, [r10 + R_FUNCTION]
    mov r10, [r10 + R_LEFTOVER]
    mov rbx, r10
    mov rbp, r10
    mov r12, r10
    mov r13, r10
    mov r14, r10
    mov r15, r10
    call r11
.globl ae3_game_returned
ae3_game_returned:

    mov r11, BASE
    mov rsp, [r11 + HOST_SP]
    mov r10, [rsp + S_REGISTERS]
    mov [r10 + R_RAX], rax
    mov [r10 + R_RDX], rdx
    movaps [r10 + R_XMM0], xmm0
    movaps [r10 + R_XMM1], xmm1
    xor eax, eax
    jmp back_to_windows

// Leaves the innermost call into the game, whatever the game was doing. Jumped to, not called.
.globl ae3_leave_game
.p2align 4
ae3_leave_game:
    mov r11, BASE
    mov rsp, [r11 + HOST_SP]
    mov r10, [rsp + S_REGISTERS]
    mov eax, 1

back_to_windows:
    mov [r10 + R_LEFT], rax
    cld
    ldmxcsr [r11 + HOST_MXCSR]
    mov rax, [r11 + HOST_BASE]
    mov BASE, rax
    mov rax, [r11 + HOST_LIMIT]
    mov LIMIT, rax
    mov rax, [r11 + HOST_BOTTOM]
    mov BOTTOM, rax

    mov rax, [rsp + S_OLD]
    mov [r11 + HOST_SP], rax
    mov rax, [rsp + S_OLD + 8]
    mov [r11 + HOST_BASE], rax
    mov rax, [rsp + S_OLD + 16]
    mov [r11 + HOST_LIMIT], rax
    mov rax, [rsp + S_OLD + 24]
    mov [r11 + HOST_BOTTOM], rax
    mov rax, [rsp + S_OLD + 32]
    mov [r11 + HOST_MXCSR], eax
    movaps xmm6, [rsp]
    movaps xmm7, [rsp + 16]
    movaps xmm8, [rsp + 32]
    movaps xmm9, [rsp + 48]
    movaps xmm10, [rsp + 64]
    movaps xmm11, [rsp + 80]
    movaps xmm12, [rsp + 96]
    movaps xmm13, [rsp + 112]
    movaps xmm14, [rsp + 128]
    movaps xmm15, [rsp + 144]
    add rsp, S_SIZE
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbx
    pop rbp
    ret

// The way out of the game. Every entry point and every watched function is a call to here, so the stack holds the address
// behind that call and, above it, the return address of the game. The way back may lead to another call than the one that came
// in: then another thread of the game goes on.
.globl ae3_leave_to_windows
.p2align 4
ae3_leave_to_windows:
    sub rsp, C_SLOT
    mov [rsp], rdi
    mov [rsp + 8], rsi
    mov [rsp + 16], rdx
    mov [rsp + 24], rcx
    mov [rsp + 32], r8
    mov [rsp + 40], r9
    movaps [rsp + 48], xmm0
    movaps [rsp + 64], xmm1
    movaps [rsp + 80], xmm2
    movaps [rsp + 96], xmm3
    movaps [rsp + 112], xmm4
    movaps [rsp + 128], xmm5
    movaps [rsp + 144], xmm6
    movaps [rsp + 160], xmm7
    xorps xmm0, xmm0 // the results are 0 until the entry says something else
    mov [rsp + C_COUNT], eax
    mov qword ptr [rsp + C_RAX], 0
    mov qword ptr [rsp + C_RDX], 0
    movaps [rsp + C_XMM0], xmm0
    movaps [rsp + C_XMM1], xmm0
    mov [rsp + C_RBX], rbx
    mov [rsp + C_RBP], rbp
    mov [rsp + C_R12], r12
    mov [rsp + C_R13], r13
    mov [rsp + C_R14], r14
    mov [rsp + C_R15], r15
    stmxcsr [rsp + C_MXCSR]
    mov qword ptr [rsp + C_NEXT], 0
    mov qword ptr [rsp + C_LEFTOVER], 0
    mov r11, BASE
    mov [rsp + C_HEADER], r11
    mov rax, [r11 + GAME_SP]
    mov [rsp + C_OUTER], rax
    mov [r11 + GAME_SP], rsp // a nested call into the game starts below this
    mov rbx, rsp

    mov rax, [r11 + HOST_BASE]
    mov BASE, rax
    mov rax, [r11 + HOST_LIMIT]
    mov LIMIT, rax
    mov rax, [r11 + HOST_BOTTOM]
    mov BOTTOM, rax
    mov rsp, [r11 + HOST_SP]
    ldmxcsr [r11 + HOST_MXCSR]
    mov rcx, rbx
    sub rsp, 32
    call ae3_from_game // GameCall *ae3_from_game(GameCall *): the call to go back to

    mov rbx, rax
    mov r11, [rbx + C_HEADER]
    mov rax, LIMIT // Windows moves the limit when a stack grows
    mov [r11 + HOST_LIMIT], rax
    mov BASE, r11
    mov rax, [r11 + GAME_LIMIT]
    mov LIMIT, rax
    mov rax, [r11 + GAME_BOTTOM]
    mov BOTTOM, rax
    mov rsp, rbx
    mov rax, [rsp + C_OUTER]
    mov [r11 + GAME_SP], rax
    ldmxcsr [rsp + C_MXCSR]
    mov rbx, [rsp + C_RBX]
    mov rbp, [rsp + C_RBP]
    mov r12, [rsp + C_R12]
    mov r13, [rsp + C_R13]
    mov r14, [rsp + C_R14]
    mov r15, [rsp + C_R15]
    mov r11, [rsp + C_NEXT]
    cmp r11, 1
    je ae3_leave_game
    ja 1f

    // No value of the Windows side may stay in a register: game code that uses it by mistake would do something else each time
    movddup xmm2, qword ptr [rsp + C_LEFTOVER]
    .irp n, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps xmm\n, xmm2
    .endr
    mov rcx, [rsp + C_LEFTOVER]
    mov rsi, rcx
    mov rdi, rcx
    mov r8, rcx
    mov r9, rcx
    mov r10, rcx
    mov r11, rcx
    mov rax, [rsp + C_RAX]
    mov rdx, [rsp + C_RDX]
    movaps xmm0, [rsp + C_XMM0]
    movaps xmm1, [rsp + C_XMM1]
    add rsp, C_SLOT + 8
    ret

1:  // Other game code takes over, as if it had been called itself
    mov rdi, [rsp]
    mov rsi, [rsp + 8]
    mov rdx, [rsp + 16]
    mov rcx, [rsp + 24]
    mov r8, [rsp + 32]
    mov r9, [rsp + 40]
    movaps xmm0, [rsp + 48]
    movaps xmm1, [rsp + 64]
    movaps xmm2, [rsp + 80]
    movaps xmm3, [rsp + 96]
    movaps xmm4, [rsp + 112]
    movaps xmm5, [rsp + 128]
    movaps xmm6, [rsp + 144]
    movaps xmm7, [rsp + 160]
    mov eax, [rsp + C_COUNT]
    add rsp, C_SLOT + 8
    jmp r11

// Saves the vector registers, calls the entry point in r11 with struct Interrupted at rbp, and takes all registers from there.
.macro LEAVE_FROM_ANYWHERE
    sub rsp, 256
    and rsp, -16
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps [rsp + \n * 16], xmm\n
    .endr
    mov rdi, rbp
    mov rsi, rsp
    cld
    call r11
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps xmm\n, [rsp + \n * 16]
    .endr
    mov rsp, rbp
    .irp r, rax, rcx, rdx, rbx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15
    pop \r
    .endr
    popfq
.endm

.macro SAVE_REGISTERS
    pushfq
    .irp r, r15, r14, r13, r12, r11, r10, r9, r8, rdi, rsi, rbp, rbx, rdx, rcx, rax
    push \r
    .endr
    mov rbp, rsp
.endm

// A way out of the game from any instruction, also one that is not a call: the exception handler leads here. The stack holds the
// address of the instruction. Everything that a call may destroy is put on the stack as struct Interrupted (call.h), the entry
// point in ae3_interrupted_entry gets its address, and what it finds there afterwards goes on.
.globl ae3_interrupted
.p2align 4
ae3_interrupted:
    SAVE_REGISTERS
    mov r11, [rip + ae3_interrupted_entry]
    LEAVE_FROM_ANYWHERE
    ret

// The same for an instruction that instruction.cpp has replaced by a call. That call leads to another one, which leads here: the stack holds the
// address behind the second call, which says which instruction it is, and above it the one behind the first.
.globl ae3_replaced
.p2align 4
ae3_replaced:
    SAVE_REGISTERS
    mov rax, [rbp + 128]
    mov [rip + ae3_replaced_by], rax
    mov rax, [rbp + 136]
    sub rax, 5
    mov [rbp + 128], rax // now it is struct Interrupted
    mov r11, [rip + ae3_replaced_entry]
    LEAVE_FROM_ANYWHERE
    ret 8

// void ae3_carry_out(Interrupted *rcx, Vector *rdx, const void *r8): carries out one instruction of the game with the registers it
// had. r8 points to a copy of it, with a jump to ae3_carried_out behind it. It must not use the stack.
.globl ae3_carry_out
.p2align 4
ae3_carry_out:
    push rbp
    push rbx
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 200
    .irp n, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps [rsp + (\n - 6) * 16], xmm\n
    .endr
    mov [rsp + 160], rcx
    mov [rsp + 168], rdx
    stmxcsr [rsp + 176]
    mov [rip + carry_out_sp], rsp
    mov [rip + carry_out_code], r8
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps xmm\n, [rdx + \n * 16]
    .endr
    mov rax, [rcx + 120]
    and eax, 0x8D5 // the flags of arithmetic only
    push rax
    popfq
    mov rax, [rcx]
    mov rdx, [rcx + 16]
    mov rbx, [rcx + 24]
    mov rbp, [rcx + 32]
    mov rsi, [rcx + 40]
    mov rdi, [rcx + 48]
    mov r8, [rcx + 56]
    mov r9, [rcx + 64]
    mov r10, [rcx + 72]
    mov r11, [rcx + 80]
    mov r12, [rcx + 88]
    mov r13, [rcx + 96]
    mov r14, [rcx + 104]
    mov r15, [rcx + 112]
    mov rcx, [rcx + 8]
    jmp [rip + carry_out_code]
.globl ae3_carried_out
ae3_carried_out:
    mov [rip + carry_out_code], rcx
    mov rcx, [rip + carry_out_sp]
    mov rcx, [rcx + 160]
    mov [rcx], rax
    mov [rcx + 16], rdx
    mov [rcx + 24], rbx
    mov [rcx + 32], rbp
    mov [rcx + 40], rsi
    mov [rcx + 48], rdi
    mov [rcx + 56], r8
    mov [rcx + 64], r9
    mov [rcx + 72], r10
    mov [rcx + 80], r11
    mov [rcx + 88], r12
    mov [rcx + 96], r13
    mov [rcx + 104], r14
    mov [rcx + 112], r15
    mov rax, [rip + carry_out_code]
    mov [rcx + 8], rax
    pushfq
    pop rax
    mov [rcx + 120], rax
    mov rdx, [rip + carry_out_sp]
    mov rdx, [rdx + 168]
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps [rdx + \n * 16], xmm\n
    .endr
    .irp n, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    movaps xmm\n, [rsp + (\n - 6) * 16]
    .endr
    ldmxcsr [rsp + 176]
    add rsp, 200
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbx
    pop rbp
    ret

.data
.p2align 3
.globl ae3_interrupted_entry
ae3_interrupted_entry: .quad 0
.globl ae3_replaced_entry
ae3_replaced_entry: .quad 0
.globl ae3_replaced_by
ae3_replaced_by: .quad 0
carry_out_sp: .quad 0
carry_out_code: .quad 0
