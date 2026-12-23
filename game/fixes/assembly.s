# PC versions of functions that were assembly in the original (src/asm/ of the decompilation). Those of the movie library are in movies.cpp. The
# others belong to the start of the program and to exceptions; they are missing pieces.
#
# A line with #@ says how a function is called, for game.json: address, name, type, places of the arguments, place of the result.

        .text

# setjmp() and longjmp(), which only Lua uses, for its errors. The buffer has room for 26 numbers of 64 bits.
#@ 0042B920 setjmp; i32 (ptr); a0; v0
        .p2align 4
        .globl f_0042B920
        .type f_0042B920, @function
f_0042B920:
        movq    %rbx, (%rdi)
        movq    %rbp, 8(%rdi)
        movq    %r12, 16(%rdi)
        movq    %r13, 24(%rdi)
        movq    %r14, 32(%rdi)
        movq    %r15, 40(%rdi)
        leaq    8(%rsp), %rax           # the stack as it is after the return
        movq    %rax, 48(%rdi)
        movq    (%rsp), %rax
        movq    %rax, 56(%rdi)
        xorl    %eax, %eax
        retq
        .size f_0042B920, . - f_0042B920

#@ 0042B978 longjmp; void (ptr, i32); a0 a1;
        .p2align 4
        .globl f_0042B978
        .type f_0042B978, @function
f_0042B978:
        movslq  %esi, %rax
        testq   %rax, %rax
        jne     1f
        incq    %rax                    # 0 would look like the first return of setjmp
1:      movq    (%rdi), %rbx
        movq    8(%rdi), %rbp
        movq    16(%rdi), %r12
        movq    24(%rdi), %r13
        movq    32(%rdi), %r14
        movq    40(%rdi), %r15
        movq    48(%rdi), %rsp
        jmpq    *56(%rdi)
        .size f_0042B978, . - f_0042B978

# sceSifWriteBackDCache() writes changed lines of the processor's cache to memory before the DMA controller reads it. A PC has nothing
# like that to do.
#@ 00438FF0 sceSifWriteBackDCache; void (ptr, i32); a0:unused a1:unused;
        .p2align 4
        .globl f_00438FF0
        .type f_00438FF0, @function
f_00438FF0:
        retq
        .size f_00438FF0, . - f_00438FF0

# _init() and _fini(): GCC's start and end of a program. They call the constructors and destructors of the global objects.
#@ 00628210 _init; void ();;
        .p2align 4
        .globl f_00628210
        .type f_00628210, @function
f_00628210:
        subq    $8, %rsp
        callq   c_001000A0            # frame_dummy
        callq   c_00428AB8            # __do_global_ctors_aux
        addq    $8, %rsp
        retq
        .size f_00628210, . - f_00628210

#@ 00628234 _fini; void ();;
        .p2align 4
        .globl f_00628234
        .type f_00628234, @function
f_00628234:
        subq    $8, %rsp
        callq   c_00100000            # __do_global_dtors_aux
        addq    $8, %rsp
        retq
        .size f_00628234, . - f_00628234

        .section .note.GNU-stack,"",@progbits
