#!/usr/bin/env python3
"""tools/stack_summary.py on a small shared library written in assembly.

Each function has a known bound (frame + max(128, 8 + callee)) or must be
left unknown, so the tool's walk is checked without depending on the
installed libc and libstdc++.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "stack_summary.py"

SOURCE = r"""
    .text
    .macro fn name
    .globl \name
    .type \name, @function
\name:
    .cfi_startproc
    .endm
    .macro end name
    .cfi_endproc
    .size \name, .-\name
    .endm

    fn leaf
    ret
    end leaf

    fn framed
    push %rbp
    sub $32, %rsp
    call leaf@PLT
    add $32, %rsp
    pop %rbp
    ret
    end framed

    # Stand-ins for the unwinder's entry points: the walk must not enter
    # them (the indirect call would make every caller unknown).
    fn _Unwind_RaiseException
    call *%rax
    ret
    end _Unwind_RaiseException

    fn _Unwind_Resume
    call *%rax
    ret
    end _Unwind_Resume

    # A throw: the return address of the call, and the path after it
    # (_Unwind_RaiseException returns when no handler is found).
    fn thrower
    push %rbx
    call _Unwind_RaiseException@PLT
    call framed@PLT
    pop %rbx
    ret
    end thrower

    # _Unwind_Resume does not return: what follows is not its path.
    fn resumer
    push %rbx
    call _Unwind_Resume@PLT
    call framed@PLT
    pop %rbx
    ret
    end resumer

    # A stack aligned down to 16: up to 15 bytes, the frame pointer
    # restores it; another mask is not known.
    fn aligned
    push %rbp
    mov %rsp,%rbp
    and $-16,%rsp
    call leaf@PLT
    mov %rbp,%rsp
    pop %rbp
    ret
    end aligned

    fn misaligned
    push %rbp
    mov %rsp,%rbp
    and $-12,%rsp
    mov %rbp,%rsp
    pop %rbp
    ret
    end misaligned

    fn via_thrower
    call thrower@PLT
    ret
    end via_thrower

    fn tail
    jmp framed@PLT
    end tail

    fn indirect
    call *%rdi
    ret
    end indirect

    fn recur
    sub $8, %rsp
    call recur@PLT
    add $8, %rsp
    ret
    end recur

    fn dynamic
    push %rbp
    mov %rsp, %rbp
    sub %rdi, %rsp
    leave
    ret
    end dynamic

    fn looping
1:  push %rax
    dec %rdi
    jnz 1b
    ret
    end looping

    # A static helper: no dynamic symbol, found by its unwind entry.
helper:
    .cfi_startproc
    push %rbx
    call leaf@PLT
    pop %rbx
    ret
    .cfi_endproc
    .size helper, .-helper

    fn via_static
    call helper
    ret
    end via_static

    # An IFUNC whose resolver can return leaf or framed.
    .globl pick
    .type pick, @gnu_indirect_function
pick:
    .cfi_startproc
    lea leaf(%rip), %rax
    lea framed(%rip), %rdx
    test %edi, %edi
    cmovne %rdx, %rax
    ret
    .cfi_endproc
    .size pick, .-pick

    fn calls_pick
    call pick@PLT
    ret
    end calls_pick

    # Two frameless routines that jump into each other's code.
    fn ping
    test %rdi, %rdi
    je 2f
    jmp pong_inner
2:  ret
    end ping

    fn pong
    sub $1, %rdi
pong_inner:
    jmp ping@PLT
    end pong

    # A frame pointer: %rsp restored from %rbp, within the frame.
    fn with_fp
    push %rbp
    mov %rsp, %rbp
    sub $48, %rsp
    lea -0x10(%rbp), %rsp
    leave
    ret
    end with_fp

    # %rbp is not this function's frame pointer (set from elsewhere).
    fn foreign_rbp
    push %rbp
    mov %rdi, %rbp
    mov %rbp, %rsp
    ret
    end foreign_rbp

    fn pop_rsp
    push %rdi
    pop %rsp
    ret
    end pop_rsp

    # %rsp set from a rip-relative address (objdump adds a `# address` note).
    fn rip_rsp
    lea leaf(%rip), %rsp
    ret
    end rip_rsp

    fn xchg_rsp
    xchg %rdi, %rsp
    ret
    end xchg_rsp

    # A resolver that takes the address of a table: implementations unknown.
    .globl from_table
    .type from_table, @gnu_indirect_function
from_table:
    .cfi_startproc
    lea table(%rip), %rax
    mov (%rax), %rax
    ret
    .cfi_endproc
    .size from_table, .-from_table

    # A computed jump: base + (index & 3) * 16, every target in the function.
    fn computed
    push %rbx
    and $3, %edi
    lea 1f(%rip), %rax
    shl $4, %edi
    add %rax, %rdi
    jmp *%rdi
    .p2align 4
1:  pop %rbx
    ret
    .p2align 4
    pop %rbx
    ret
    .p2align 4
    pop %rbx
    ret
    .p2align 4
    pop %rbx
    ret
    end computed

    # The base taken above the mask, as glibc's memmove does.
    fn base_first
    lea 1f(%rip), %r9
    and $1, %ecx
    shl $4, %ecx
    add %r9, %rcx
    jmp *%rcx
    .p2align 4
1:  ret
    .p2align 4
    ret
    end base_first

    # The base register changed between the lea and the add.
    fn base_changed
    lea 1f(%rip), %r9
    and $1, %ecx
    mov %rdi, %r9
    shl $4, %ecx
    add %r9, %rcx
    jmp *%rcx
    .p2align 4
1:  ret
    .p2align 4
    ret
    end base_changed

    # An instruction that writes registers it does not name, in the window.
    fn implicit_write
    and $1, %ecx
    lea 1f(%rip), %r9
    rep movsb
    shl $4, %ecx
    add %r9, %rcx
    jmp *%rcx
    .p2align 4
1:  ret
    .p2align 4
    ret
    end implicit_write

    # The same, but the index is not masked.
    fn unmasked
    lea 1f(%rip), %rax
    shl $4, %edi
    add %rax, %rdi
    jmp *%rdi
    .p2align 4
1:  ret
    end unmasked

    # The same, but a jump enters between the mask and the jump.
    fn entered
    test %rsi, %rsi
    jne 2f
    and $1, %edi
2:  lea 1f(%rip), %rax
    shl $4, %edi
    add %rax, %rdi
    jmp *%rdi
    .p2align 4
1:  ret
    .p2align 4
    ret
    end entered

    # A target past the function's end.
    fn outside
    and $7, %edi
    lea 1f(%rip), %rax
    shl $4, %edi
    add %rax, %rdi
    jmp *%rdi
    .p2align 4
1:  ret
    end outside

    .section .data.rel.ro,"aw"
table:
    .quad leaf
    .text

    # A helper that pops its frame and jumps back (a tail call): the cycle
    # is taken with %rsp at its entry value, a loop and not recursion.
    fn tc_a
    push %rbx
    call leaf@PLT
    pop %rbx
    test %rdi, %rdi
    je 1f
    jmp tc_b@PLT
1:  ret
    end tc_a

    fn tc_b
    sub $1, %rdi
    jmp tc_a@PLT
    end tc_b

    # The same cycle with the frame still on the stack: recursion (and a
    # loop when the jump is to the function itself).
    fn td_a
    push %rbx
    jmp td_b@PLT
    end td_a

    fn td_b
    test %rdi, %rdi
    je 1f
    jmp td_a@PLT
1:  ret
    end td_b

    fn tc_deep
    push %rbx
    test %rdi, %rdi
    je 1f
    jmp tc_deep@PLT
1:  pop %rbx
    ret
    end tc_deep

    # A function pointer passed as an argument and only jumped through.
    fn run_cb
    test %rdi, %rdi
    je 1f
    jmp *%rdx
1:  ret
    end run_cb

    fn gives_cb
    sub $24, %rsp
    lea framed(%rip), %rdx
    call run_cb@PLT
    add $24, %rsp
    ret
    end gives_cb

    # Two possible callbacks, joined where the paths meet: the larger.
    fn gives_either
    lea leaf(%rip), %rdx
    test %rdi, %rdi
    je 1f
    lea framed(%rip), %rdx
1:  jmp run_cb@PLT
    end gives_either

    # The callee overwrites the register before the jump.
    fn clobbers_cb
    mov %rdi, %rdx
    jmp *%rdx
    end clobbers_cb

    fn gives_clobbered
    lea framed(%rip), %rdx
    jmp clobbers_cb@PLT
    end gives_clobbered

    # A call in between: %rdx is the callee's to change.
    fn cb_after_call
    lea framed(%rip), %rdx
    call leaf@PLT
    call *%rdx
    ret
    end cb_after_call

    # Instructions that write only their last operand keep %rdx; a
    # one-operand imul writes %rdx:%rax.
    fn cb_kept
    lea framed(%rip), %rdx
    imul $0x88, %rdi, %r8
    cmove %rsi, %rcx
    call *%rdx
    ret
    end cb_kept

    fn cb_imul1
    lea framed(%rip), %rdx
    imul %rdi
    call *%rdx
    ret
    end cb_imul1

    # A 32-bit copy is no pointer.
    fn cb_truncated
    lea framed(%rip), %rdx
    mov %edx, %ecx
    call *%rcx
    ret
    end cb_truncated

    # A null callback: the callee never jumps through it on that path.
    fn gives_null
    xor %edx, %edx
    jmp run_cb@PLT
    end gives_null

    # Code no path reaches takes no stack.
    fn dead_frame
    jmp 1f
    sub $512, %rsp
    add $512, %rsp
1:  ret
    end dead_frame

    # A frame on only one path counts on that path.
    fn one_path
    test %rdi, %rdi
    je 1f
    sub $64, %rsp
    add $64, %rsp
    ret
1:  push %rbx
    pop %rbx
    ret
    end one_path

    # Paths that meet with different offsets.
    fn uneven
    test %rdi, %rdi
    je 1f
    push %rbx
1:  ret
    end uneven

    # A call that cannot return: the code after it is another path.
    fn spin
1:  jmp 1b
    end spin

    fn noret_call
    test %rdi, %rdi
    je 1f
    push %rbx
    call spin@PLT
1:  ret
    end noret_call

    # Falling through the end runs into the next function's code.
    fn falls_off
    sub $8, %rsp
    add $8, %rsp
    end falls_off

    fn after_falls
    ret
    end after_falls

    # Exception landing pads (.gcc_except_table, reached by the unwinder):
    # the pad runs at the offset of the call that threw.
    fn lp_deep
    .cfi_lsda 0x1b, .Llsda_deep
    push %rbx
.Lcs_deep:
    call leaf@PLT
.Lcs_deep_end:
    pop %rbx
    ret
.Lpad_deep:
    call framed@PLT
    pop %rbx
    ret
    end lp_deep

    # The call cannot return normally; what it calls may still throw.
    fn lp_noret
    .cfi_lsda 0x1b, .Llsda_noret
    push %rbx
.Lcs_noret:
    call spin@PLT
.Lcs_noret_end:
.Lpad_noret:
    call framed@PLT
    pop %rbx
    ret
    end lp_noret

    # The only way back is the catch handler: a call of it returns.
    fn catches
    .cfi_lsda 0x1b, .Llsda_catches
    push %rbx
.Lcs_catches:
    call spin@PLT
.Lcs_catches_end:
.Lpad_catches:
    pop %rbx
    ret
    end catches

    fn after_catch
    call catches@PLT
    sub $256, %rsp
    add $256, %rsp
    ret
    end after_catch

    .section .gcc_except_table,"a",@progbits
.Llsda_deep:
    .byte 0xff, 0xff, 0x01
    .uleb128 .Lcs_deep_tab_end - .Lcs_deep_tab
.Lcs_deep_tab:
    .uleb128 .Lcs_deep - lp_deep
    .uleb128 .Lcs_deep_end - .Lcs_deep
    .uleb128 .Lpad_deep - lp_deep
    .uleb128 0
.Lcs_deep_tab_end:
.Llsda_noret:
    .byte 0xff, 0xff, 0x01
    .uleb128 .Lcs_noret_tab_end - .Lcs_noret_tab
.Lcs_noret_tab:
    .uleb128 .Lcs_noret - lp_noret
    .uleb128 .Lcs_noret_end - .Lcs_noret
    .uleb128 .Lpad_noret - lp_noret
    .uleb128 0
.Lcs_noret_tab_end:
.Llsda_catches:
    .byte 0xff, 0xff, 0x01
    .uleb128 .Lcs_catches_tab_end - .Lcs_catches_tab
.Lcs_catches_tab:
    .uleb128 .Lcs_catches - catches
    .uleb128 .Lcs_catches_end - .Lcs_catches
    .uleb128 .Lpad_catches - catches
    .uleb128 0
.Lcs_catches_tab_end:
    .text

    # A trap ends its path (the code GCC emits for __builtin_trap and
    # unreachable code, a cold part that starts with ud2): nothing runs on.
    fn traps
    sub $24, %rsp
    test %rdi, %rdi
    je 1f
    add $24, %rsp
    ret
1:  ud2
    end traps

    fn halts
    hlt
    end halts

    # int3 resumes after it when a handler returns: it does not end a path.
    fn breaks
    int3
    end breaks

    fn after_breaks
    ret
    end after_breaks

    # glibc's second computed-jump form: the index masked in an earlier
    # block, scaled by shl and lea (r,r,2) to 96 bytes, added to the base
    # in the jump's own register; 16 entries of 96 bytes.
    fn mm_like
    mov %edi, %ecx
    and $0xf, %ecx
    cmp $3, %rsi
    jb 3f
    shl $5, %ecx
    lea (%rcx,%rcx,2), %r8d
    lea 1f(%rip), %rdx
    add %r8, %rdx
    jmp *%rdx
3:  ret
    .p2align 4
1:  .rept 16
    push %rbx
    pop %rbx
    ret
    # 7-byte nops: an offset of 32 or 64 into an entry is no instruction.
    .rept 13
    .byte 0x0f, 0x1f, 0x80, 0, 0, 0, 0
    .endr
    .byte 0x66, 0x90
    .endr
    end mm_like

    # A path into the jump's block that skips the mask.
    fn mm_path
    mov %edi, %ecx
    test %rsi, %rsi
    jne 2f
    and $0xf, %ecx
2:  shl $5, %ecx
    lea (%rcx,%rcx,2), %r8d
    lea 1f(%rip), %rdx
    add %r8, %rdx
    jmp *%rdx
    .p2align 4
1:  .rept 16
    push %rbx
    pop %rbx
    ret
    # 7-byte nops: an offset of 32 or 64 into an entry is no instruction.
    .rept 13
    .byte 0x0f, 0x1f, 0x80, 0, 0, 0, 0
    .endr
    .byte 0x66, 0x90
    .endr
    end mm_path

    # An 8-bit write keeps the upper bits: the index is not known.
    fn mm_partial
    and $0xf, %ecx
    mov $1, %cl
    shl $5, %ecx
    lea (%rcx,%rcx,2), %r8d
    lea 1f(%rip), %rdx
    add %r8, %rdx
    jmp *%rdx
    .p2align 4
1:  .rept 16
    push %rbx
    pop %rbx
    ret
    # 7-byte nops: an offset of 32 or 64 into an entry is no instruction.
    .rept 13
    .byte 0x0f, 0x1f, 0x80, 0, 0, 0, 0
    .endr
    .byte 0x66, 0x90
    .endr
    end mm_partial

    # A mask too large for the table: a target past the function.
    fn mm_out
    and $0x1f, %ecx
    shl $5, %ecx
    lea (%rcx,%rcx,2), %r8d
    lea 1f(%rip), %rdx
    add %r8, %rdx
    jmp *%rdx
    .p2align 4
1:  .rept 16
    push %rbx
    pop %rbx
    ret
    # 7-byte nops: an offset of 32 or 64 into an entry is no instruction.
    .rept 13
    .byte 0x0f, 0x1f, 0x80, 0, 0, 0, 0
    .endr
    .byte 0x66, 0x90
    .endr
    end mm_out

    # ret to a pushed address is an indirect jump.
    fn push_ret
    lea leaf(%rip), %rax
    push %rax
    ret
    end push_ret

    .section .note.GNU-stack,"",@progbits
"""

# Two versions of one function, and a library that imports the default one.
VERSIONED = r"""
    .text
    .globl old_impl, new_impl
    .type old_impl, @function
old_impl:
    .cfi_startproc
    ret
    .cfi_endproc
    .size old_impl, .-old_impl
    .type new_impl, @function
new_impl:
    .cfi_startproc
    sub $64, %rsp
    add $64, %rsp
    ret
    .cfi_endproc
    .size new_impl, .-new_impl
    .symver old_impl, thing@V1
    .symver new_impl, thing@@V2
    .section .note.GNU-stack,"",@progbits
"""
# glibc's shape of the fatal-error path: __libc_fatal and an error printer
# call a message routine that never returns and recurses; an allocator
# calls the printer on one path. Also a function that never returns but is
# no fatal exit (it ends in a routine that returns to it in a loop).
FATAL_SRC = r"""
    .text
    .macro fn name
    .globl \name
    .type \name, @function
\name:
    .cfi_startproc
    .endm
    .macro end name
    .cfi_endproc
    .size \name, .-\name
    .endm

    fn abort
    ud2
    end abort

message:
    .cfi_startproc
    push %rbp
    sub $256, %rsp
    call message
    call abort@PLT
    .cfi_endproc
    .size message, .-message

    fn __libc_fatal
    push %rbp
    call message
    .cfi_endproc
    .size __libc_fatal, .-__libc_fatal

printerr:
    .cfi_startproc
    push %rbp
    call message
    .cfi_endproc
    .size printerr, .-printerr

    fn alloc
    push %rbx
    sub $16, %rsp
    test %rdi, %rdi
    je 1f
    add $16, %rsp
    pop %rbx
    ret
1:  call printerr
    end alloc

    fn spin_step
    ret
    end spin_step

    # The dynamic loader's fatal exit, by its name (its printer recurses
    # into it, here directly): a call of it is the fatal-error path.
    fn _dl_fatal_printf
    push %rbp
    sub $512, %rsp
    call _dl_fatal_printf@PLT
    add $512, %rsp
    pop %rbp
    ret
    end _dl_fatal_printf

    fn calls_ld_fatal
    push %rbx
    test %rdi, %rdi
    je 1f
    pop %rbx
    ret
1:  call _dl_fatal_printf@PLT
    pop %rbx
    ret
    end calls_ld_fatal

    # std::terminate and __cxa_call_terminate, by their names: they call
    # the terminate handler through a pointer, and a call of either is the
    # fatal-error path (the handler is not followed).
    fn _ZSt9terminatev
    push %rbp
    sub $512, %rsp
    mov handler_slot(%rip), %rax
    call *%rax
    add $512, %rsp
    pop %rbp
    ret
    end _ZSt9terminatev

    fn __cxa_call_terminate
    push %rbp
    mov handler_slot(%rip), %rax
    call *%rax
    call _ZSt9terminatev@PLT
    pop %rbp
    ret
    end __cxa_call_terminate

    fn calls_terminate
    push %rbx
    test %rdi, %rdi
    je 1f
    pop %rbx
    ret
1:  call _ZSt9terminatev@PLT
    pop %rbx
    ret
    end calls_terminate

    # Like __cxa_throw: the unwinder, then std::terminate when it returns
    # (no handler). The throw leaves by the unwinder, so this is no
    # fatal-error path: its callers count it and get a `throws` line.
    fn _Unwind_RaiseException
    # (The stand-in only returns: the unwinder is known by its name.)
    ret
    end _Unwind_RaiseException

    fn throw_then_terminate
    push %rbp
    sub $64, %rsp
    call _Unwind_RaiseException@PLT
    call _ZSt9terminatev@PLT
    end throw_then_terminate

    # The same one call further away: a routine that calls it, then
    # std::terminate.
    fn wraps_throw
    push %rbp
    call throw_then_terminate@PLT
    call _ZSt9terminatev@PLT
    end wraps_throw

    fn calls_throw
    push %rbx
    call throw_then_terminate@PLT
    pop %rbx
    ret
    end calls_throw

    fn calls_wrapped_throw
    push %rbx
    call wraps_throw@PLT
    pop %rbx
    ret
    end calls_wrapped_throw

    fn calls_call_terminate
    push %rbx
    test %rdi, %rdi
    je 1f
    pop %rbx
    ret
1:  call __cxa_call_terminate@PLT
    pop %rbx
    ret
    end calls_call_terminate

    # A FATAL export whose only exit is a jump to a routine that returns:
    # that routine is no fatal-error path, and its callers count it.
    fn __chk_fail
    jmp work@PLT
    end __chk_fail

    # It returns through a tail jump (it has no ret of its own).
    fn work
    sub $4096, %rsp
    add $4096, %rsp
    jmp spin_step@PLT
    end work

    fn uses_work
    call work@PLT
    ret
    end uses_work

    # Every path ends in abort, but one only after a call that returns:
    # still a fatal-error path.
    fn reports
    push %rbx
    test %rdi, %rdi
    je 1f
    call spin_step@PLT
1:  call abort@PLT
    end reports

    fn calls_reports
    sub $8, %rsp
    test %rdi, %rdi
    je 1f
    call reports@PLT
1:  add $8, %rsp
    ret
    end calls_reports

    # One path ends in abort, the other falls through to a ret: not fatal.
    fn sometimes
    push %rbx
    test %rdi, %rdi
    je 1f
    call abort@PLT
1:  pop %rbx
    ret
    end sometimes

    fn calls_sometimes
    call sometimes@PLT
    ret
    end calls_sometimes

    # malloc's shape: an allocator and a set-up routine that call each
    # other (the set-up allocates with the allocator, which may set up).
    fn cyc_alloc
    push %rbx
    test %rdi, %rdi
    je 1f
    call cyc_setup@PLT
1:  pop %rbx
    ret
    end cyc_alloc

    fn cyc_setup
    sub $32, %rsp
    call cyc_alloc@PLT
    add $32, %rsp
    ret
    end cyc_setup

    # A cycle that does not pass through the bounded routine.
    fn other_a
    push %rbx
    call other_b@PLT
    pop %rbx
    ret
    end other_a

    fn other_b
    call other_a@PLT
    ret
    end other_b

    # operator new's shape: allocate, else call the new handler and retry,
    # else end the program.
    fn _ZSt15get_new_handlerv
    xor %eax, %eax
    ret
    end _ZSt15get_new_handlerv

    fn opnew
    push %rbx
1:  call spin_step@PLT
    test %rax, %rax
    jne 2f
    call _ZSt15get_new_handlerv@PLT
    test %rax, %rax
    je 3f
    call *%rax
    jmp 1b
2:  pop %rbx
    ret
3:  call abort@PLT
    end opnew

    # An indirect call that is not the new handler stays unknown.
    fn not_handler
    call spin_step@PLT
    test %rax, %rax
    je 1f
    call *%rax
1:  ret
    end not_handler

    # Never returns, but is no fatal exit: it keeps calling a routine
    # that returns.
    fn spinner
1:  call spin_step@PLT
    jmp 1b
    end spinner

    fn calls_spinner
    call spinner@PLT
    ret
    end calls_spinner

    .data
handler_slot:
    .quad 0

    .section .note.GNU-stack,"",@progbits
"""
# bound and the line's keyword
FATAL_EXPECT = {"alloc": (8 + 16 + 128, "stack-nonfatal"), "calls_spinner": (8 + 8 + 128, "stack"),
                "opnew": (8 + 8 + 128, "stack-nonfatal-nohandler"), "not_handler": None,
                "uses_work": (8 + 4096 + 128, "stack"), "calls_reports": (8 + 128, "stack-nonfatal"),
                "calls_sometimes": (8 + 8 + 128, "stack-nonfatal"),
                "calls_ld_fatal": (8 + 128, "stack-nonfatal"),
                "calls_terminate": (8 + 128, "stack-nonfatal"),
                "calls_call_terminate": (8 + 128, "stack-nonfatal"),
                # The throw is counted (8 + 64 + R + the unwinder's 128 as
                # inserted), not dropped as a fatal-error path.
                "calls_throw": (8 + 8 + 8 + 64 + 8 + 120, "stack-nonfatal"),
                "calls_wrapped_throw": (8 + 8 + 8 + 8 + 8 + 64 + 8 + 120, "stack-nonfatal")}

# Calls through GOT slots, as libstdc++ calls its own exported routines
# (linked without -Bsymbolic, so the calls stay `call *X(%rip)`). got_throw
# ends with such a call of a routine that cannot return: the unwinder, then
# std::terminate, both through slots. Nothing follows the call, and the
# path ends there; a slot call counts as its target, so got_thrower cannot
# return.
GOT_SRC = FATAL_SRC.split("    fn abort", 1)[0] + r"""
    fn _Unwind_RaiseException
    ret
    end _Unwind_RaiseException

    fn _ZSt9terminatev
    push %rbp
    mov handler(%rip), %rax
    call *%rax
    end _ZSt9terminatev

    fn got_thrower
    push %rbp
    sub $64, %rsp
    call *_Unwind_RaiseException@GOTPCREL(%rip)
    call *_ZSt9terminatev@GOTPCREL(%rip)
    end got_thrower

    fn got_throw
    push %rbx
    call *got_thrower@GOTPCREL(%rip)
    end got_throw

    .data
handler:
    .quad 0

    .section .note.GNU-stack,"",@progbits
"""
# --depth cyc_setup 1: cyc_alloc -> cyc_setup -> cyc_alloc, whose call of
# cyc_setup is not taken: 8 + max(128, 8 + 32 + max(128, 8 + (8 + max(128, 8 + 0)))).
DEPTH_EXPECT = {"cyc_alloc": (8 + 8 + 32 + 8 + 8 + 128, "stack-depth"),
                "cyc_setup": (32 + 8 + 8 + 128, "stack-depth")}

VERSIONS = "V1 { global: thing; local: *; };\nV2 { global: thing; } V1;\n"
USER = r"""
    .text
    .globl calls_thing
    .type calls_thing, @function
calls_thing:
    .cfi_startproc
    call thing@PLT
    ret
    .cfi_endproc
    .size calls_thing, .-calls_thing
    .section .note.GNU-stack,"",@progbits
"""

# The functions whose walk reaches the unwinder.
THROWS = {"thrower", "resumer", "via_thrower"}

EXPECT = {
    "leaf": 128,
    "framed": 8 + 32 + 8 + 128,
    "thrower": 8 + 8 + (8 + 32 + 8 + 128),
    "resumer": 8 + 128,
    "aligned": 8 + 15 + 8 + 128,
    "misaligned": None,
    "via_thrower": 8 + (8 + 8 + 8 + 32 + 8 + 128),
    "tail": 8 + 32 + 8 + 128,
    "via_static": 8 + 8 + 8 + 128,
    "pick": 8 + 32 + 8 + 128,
    "calls_pick": 8 + (8 + 32 + 8 + 128),
    "ping": 128,
    "indirect": None,
    "recur": None,
    "dynamic": None,
    "looping": None,
    "with_fp": 8 + 48 + 128,
    "foreign_rbp": None,
    "pop_rsp": None,
    "xchg_rsp": None,
    "rip_rsp": None,
    "from_table": None,
    "computed": 8 + 128,
    "unmasked": None,
    "base_first": 128,
    "base_changed": None,
    "implicit_write": None,
    "entered": None,
    "outside": None,
    "tc_a": 8 + 8 + 128,
    "tc_b": 8 + 8 + 128,
    "tc_deep": None,
    "td_a": None,
    "run_cb": None,
    "gives_cb": 24 + 8 + (8 + 32 + 8 + 128),
    "gives_either": 8 + 32 + 8 + 128,
    "clobbers_cb": None,
    "gives_clobbered": None,
    "cb_after_call": None,
    "cb_truncated": None,
    "cb_kept": 8 + (8 + 32 + 8 + 128),
    "cb_imul1": None,
    "dead_frame": 128,
    "gives_null": 128,
    "one_path": 64 + 128,
    "uneven": None,
    "push_ret": None,
    "lp_deep": 8 + 8 + (8 + 32 + 8 + 128),
    "lp_noret": 8 + 8 + (8 + 32 + 8 + 128),
    "after_catch": 256 + 128,
    "mm_like": 8 + 128,
    "mm_path": None,
    "mm_partial": None,
    "mm_out": None,
    "noret_call": 8 + 8 + 128,
    "falls_off": None,
    "traps": 24 + 128,
    "halts": 128,
    "breaks": None,
}
VERSIONED_EXPECT = {"thing": 64 + 128, "calls_thing": 8 + 64 + 128}
REASONS = {
    "indirect": "indirect call",
    "recur": "recursive",
    "dynamic": "%rsp written by",
    "looping": "grows in a loop",
    "foreign_rbp": "not this function's frame pointer",
    "pop_rsp": "pop %rsp",
    "xchg_rsp": "xchg",
    "rip_rsp": "%rsp written by 'lea",
    "from_table": "address of data",
    "unmasked": "not base + bounded index",
    "base_changed": "the base of the jump",
    "implicit_write": "may change at",
    "entered": "enters the index computation",
    "outside": "no instruction of the function",
    "tc_deep": "grows in a loop",
    "td_a": "recursive",
    "run_cb": "indirect jmp",
    "gives_clobbered": "is set by 'mov %rdi,%rdx'",
    "cb_after_call": "indirect call",
    "cb_truncated": "indirect call",
    "cb_imul1": "indirect call",
    "uneven": "different stack offsets meet",
    "push_ret": "a return to a pushed address",
    "mm_path": "not known on every path",
    "mm_partial": "not known on every path",
    "mm_out": "no instruction of the function",
    "falls_off": "runs on past its end",
    "breaks": "runs on past its end",
}


# A dynamic loader's __rtld_malloc (SLV-251): rtld stores its minimal malloc
# at start-up and the malloc it looks up by name later; a call through the
# slot takes the larger. With BAD, a third store of another value; with
# JOIN, a store reached by a jump with another value; TAKEN, a store
# through the slot's address; RELOC, its address in data; INIT, a slot
# that does not start as zero; OTHER, free looked up by another routine
# than malloc (so the malloc lookup is no lookup by name we know);
# VERSION, the lookups name another symbol version than GLIBC_2.2.5.
# A jump table whose index is the difference of two masked alignments, as
# in glibc's SSE string compare: 15 + (a & 15) - (b & 15) after a swap that
# makes b > a, so 0..14; every pair is run to the jump. Entries past the
# table point outside the function. NOCMP: no compare (0..30); WRONG: the
# compare the other way round (16..30); ENTER: a jump enters after the
# compare; CMPIMM and INCDX: a branch on flags another instruction set
# (`cmp $3,%edx`, `dec %edx`), which could take the unswapped path with
# b < a; PCMPI: pcmpistri, which writes %ecx without naming it; WTAB: the
# table in writable data. NOP: a `nop` between the compare and a second
# `je` keeps the compare's flags, so it is still bounded.
JUMP_TABLE = r"""
    .text
    .globl cmpjt
    .type cmpjt, @function
cmpjt:
    .cfi_startproc
.ifdef ENTER
    test %rdx, %rdx
    jne .Lenter
.endif
    mov %esi, %ecx
    mov %edi, %eax
    and $0xf, %ecx
    and $0xf, %eax
.ifndef NOCMP
    cmp %eax, %ecx
    je .Leq
.ifdef WRONG
    jb .Lgo
.else
    ja .Lgo
.endif
.ifdef CMPIMM
    cmp $3, %edx
    je .Lgo
.endif
.ifdef INCDX
    dec %edx
    je .Lgo
.endif
.ifdef NOP
    nop
    je .Lgo
.endif
    xchg %eax, %ecx
.endif
.Lgo:
    movdqa (%rdi), %xmm2
.ifdef PCMPI
    pcmpistri $0x1a, (%rdi), %xmm2
.endif
.Lenter:
    lea 0xf(%rax), %r9
    sub %rcx, %r9
    lea .Ltab(%rip), %r10
    movslq (%r10,%r9,4), %r9
    lea (%r10,%r9,1), %r10
    jmp *%r10
.Leq:
    ret
.Lt0:
    ret
.Lt1:
    ret
.Lt2:
    ret
.Lt3:
    ret
.Lt4:
    ret
.Lt5:
    ret
.Lt6:
    ret
.Lt7:
    ret
.Lt8:
    ret
.Lt9:
    ret
.Lt10:
    ret
.Lt11:
    ret
.Lt12:
    ret
.Lt13:
    ret
.Lt14:
    sub $512, %rsp
    add $512, %rsp
    ret
    .cfi_endproc
    .size cmpjt, .-cmpjt

.ifdef WTAB
    .data
.else
    .section .rodata
.endif
    .p2align 2
.Ltab:
    .long .Lt0-.Ltab
    .long .Lt1-.Ltab
    .long .Lt2-.Ltab
    .long .Lt3-.Ltab
    .long .Lt4-.Ltab
    .long .Lt5-.Ltab
    .long .Lt6-.Ltab
    .long .Lt7-.Ltab
    .long .Lt8-.Ltab
    .long .Lt9-.Ltab
    .long .Lt10-.Ltab
    .long .Lt11-.Ltab
    .long .Lt12-.Ltab
    .long .Lt13-.Ltab
    .long .Lt14-.Ltab
    .fill 16, 4, 0x10000000

    .section .note.GNU-stack,"",@progbits
"""


RTLD = r"""
    .text
    .globl __tls_get_addr
    .type __tls_get_addr, @function
__tls_get_addr:
    .cfi_startproc
    push %rbx
    call *rtld_slot(%rip)
    pop %rbx
    ret
    .cfi_endproc
    .size __tls_get_addr, .-__tls_get_addr

    # A caller of another hook: realloc.
    .globl resize
    .type resize, @function
resize:
    .cfi_startproc
    push %rbx
    call *realloc_slot(%rip)
    pop %rbx
    ret
    .cfi_endproc
    .size resize, .-resize

    .type minimal_realloc, @function
minimal_realloc:
    .cfi_startproc
    sub $32, %rsp
    add $32, %rsp
    ret
    .cfi_endproc
    .size minimal_realloc, .-minimal_realloc

    .type minimal, @function
minimal:
    .cfi_startproc
    sub $64, %rsp
    add $64, %rsp
    ret
    .cfi_endproc
    .size minimal, .-minimal

    .type lookup, @function
lookup:
    .cfi_startproc
    xor %eax, %eax
    ret
    .cfi_endproc
    .size lookup, .-lookup

    .type other_lookup, @function
other_lookup:
    .cfi_startproc
    xor %eax, %eax
    ret
    .cfi_endproc
    .size other_lookup, .-other_lookup

    .type init_stubs, @function
init_stubs:
    .cfi_startproc
    lea minimal(%rip), %rax
    mov %rax, rtld_slot(%rip)
    lea minimal_realloc(%rip), %rax
    mov %rax, realloc_slot(%rip)
    ret
    .cfi_endproc
    .size init_stubs, .-init_stubs

    .type init_real, @function
init_real:
    .cfi_startproc
    push %r12
    lea version(%rip), %rdx
    lea name_malloc(%rip), %rsi
    call lookup
    mov %rax, %r12
    mov %r12, rtld_slot(%rip)
    lea name_calloc(%rip), %rsi
    call lookup
    mov %rax, calloc_slot(%rip)
    lea name_realloc(%rip), %rsi
    call lookup
    mov %rax, realloc_slot(%rip)
    lea name_free(%rip), %rsi
.ifdef OTHER
    call other_lookup
.else
    call lookup
.endif
    mov %rax, free_slot(%rip)
.ifdef TAKEN
    lea rtld_slot(%rip), %rdi
    mov %rax, (%rdi)
.endif
.ifdef BAD
    mov %rdi, rtld_slot(%rip)
.endif
.ifdef JOIN
    test %rdi, %rdi
    jne 1f
    lea minimal(%rip), %rax
1:
    mov %rax, rtld_slot(%rip)
.endif
    pop %r12
    ret
    .cfi_endproc
    .size init_real, .-init_real

    .section .rodata
version:
.ifdef VERSION
    .asciz "GLIBC_2.99"
.else
    .asciz "GLIBC_2.2.5"
.endif
name_malloc:
    .asciz "malloc"
name_calloc:
    .asciz "calloc"
name_free:
    .asciz "free"
name_realloc:
    .asciz "realloc"
    .data
rtld_slot:
.ifdef INIT
    .quad 1
.else
    .quad 0
.endif
calloc_slot:
    .quad 0
free_slot:
    .quad 0
realloc_slot:
    .quad 0
.ifdef RELOC
    .quad rtld_slot
.endif
"""
MALLOC = r"""
    .text
    .globl malloc
    .type malloc, @function
malloc:
    sub $200, %rsp
    add $200, %rsp
    ret
    .size malloc, .-malloc

    .globl realloc
    .type realloc, @function
realloc:
    sub $300, %rsp
    add $300, %rsp
    ret
    .size realloc, .-realloc
"""
MALLOC_VERSION = "GLIBC_2.2.5 { global: malloc; realloc; local: *; };\n"

# A dynamic loader's mutex hooks (SLV-251): rtld stores its no-op stub
# into both at start-up, then libc's pthread_mutex_lock and _unlock, which
# it looks up by name and version (l_addr + st_value, or st_value alone for
# an absolute symbol). The lock is called through its slot, the unlock
# through a register loaded from its slot. With BAD, a store of another
# value; with ALIAS, the lock slot's address taken; with OTHER, a store of
# a symbol looked up by another name.
RTLD_MUTEX = r"""
    .text
    .globl __tls_get_addr
    .type __tls_get_addr, @function
__tls_get_addr:
    .cfi_startproc
    push %rbx
    call *lock_slot(%rip)
    mov unlock_slot(%rip), %rdx
    call *%rdx
    pop %rbx
    ret
    .cfi_endproc
    .size __tls_get_addr, .-__tls_get_addr

    .type stub, @function
stub:
    .cfi_startproc
    ret
    .cfi_endproc
    .size stub, .-stub

    .type lookup, @function
lookup:
    .cfi_startproc
    xor %eax, %eax
    ret
    .cfi_endproc
    .size lookup, .-lookup

    .type init_stubs, @function
init_stubs:
    .cfi_startproc
    lea stub(%rip), %rax
    mov %rax, lock_slot(%rip)
    mov %rax, unlock_slot(%rip)
    ret
    .cfi_endproc
    .size init_stubs, .-init_stubs

    .type mutex_init, @function
mutex_init:
    .cfi_startproc
    push %rbx
    mov %rdi, %rbx
    lea version(%rip), %rcx
.ifdef OTHER
    lea name_other(%rip), %rsi
.else
    lea name_lock(%rip), %rsi
.endif
    call lookup
    mov %rax, %rdx
    test %rbx, %rbx
    je 1f
    mov (%rbx), %rax
    jmp 2f
1:  xor %eax, %eax
2:  add 0x8(%rdx), %rax
    mov %rax, lock_slot(%rip)
    lea version(%rip), %rcx
    lea name_unlock(%rip), %rsi
    mov %rbx, %rdi
    call lookup
    mov %rax, %rdx
    mov (%rbx), %rax
    add 0x8(%rdx), %rax
    mov %rax, unlock_slot(%rip)
.ifdef BAD
    mov %rdi, lock_slot(%rip)
.endif
.ifdef ALIAS
    lea lock_slot(%rip), %rdi
    mov %rax, (%rdi)
.endif
    pop %rbx
    ret
    .cfi_endproc
    .size mutex_init, .-mutex_init

    .section .rodata
name_lock:
    .asciz "pthread_mutex_lock"
name_unlock:
    .asciz "pthread_mutex_unlock"
name_other:
    .asciz "pthread_cond_wait"
version:
    .asciz "GLIBC_2.2.5"
    .bss
lock_slot:
    .zero 8
unlock_slot:
    .zero 8
"""
PTHREAD = r"""
    .text
    .globl pthread_mutex_lock
    .type pthread_mutex_lock, @function
pthread_mutex_lock:
    sub $300, %rsp
    add $300, %rsp
    ret
    .size pthread_mutex_lock, .-pthread_mutex_lock
    .globl pthread_mutex_unlock
    .type pthread_mutex_unlock, @function
pthread_mutex_unlock:
    sub $100, %rsp
    add $100, %rsp
    ret
    .size pthread_mutex_unlock, .-pthread_mutex_unlock
"""
PTHREAD_VERSION = "GLIBC_2.2.5 { global: pthread_mutex_lock; pthread_mutex_unlock; local: *; };\n"


def main():
    cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if cc is None or shutil.which("objdump") is None or shutil.which("readelf") is None:
        print("check_stack_summary: no cc, objdump or readelf; skipped")
        return 77
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "t.s").write_text(SOURCE)
        lib = tmp / "libt.so"
        subprocess.run([cc, "-shared", "-nostdlib", "-Wl,-Bsymbolic", "-o", str(lib), str(tmp / "t.s")], check=True)
        run = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(lib), "--inserted", "leaf",
                              "--inserted", "framed", *EXPECT], capture_output=True, text=True)
        # The exception tables' CIE with a letter the reader does not know:
        # after R (the starts are known), only its functions are unknown;
        # before R, which function an entry covers is not known, and every
        # function of the library is.
        broken = {}
        for aug, names in ((b"zRX", ("lp_deep", "framed")), (b"zXR", ("lp_deep", "framed"))):
            data = lib.read_bytes()
            assert data.count(b"zLR\0") == 1, "one CIE with an LSDA"
            (tmp / "libb.so").write_bytes(data.replace(b"zLR\0", aug + b"\0"))
            broken[aug] = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libb.so"), *names],
                                         capture_output=True, text=True)
        thrown = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(lib), "--inserted", "thrower",
                                 "leaf"], capture_output=True, text=True)
        (tmp / "r.s").write_text(RTLD)
        (tmp / "m.s").write_text(MALLOC)
        (tmp / "m.map").write_text(MALLOC_VERSION)
        subprocess.run([cc, "-shared", "-nostdlib", f"-Wl,--version-script={tmp / 'm.map'}", "-o",
                        str(tmp / "libm.so"), str(tmp / "m.s")], check=True)
        rtld = {}
        for bad in (False, "BAD", "JOIN", "TAKEN", "RELOC", "INIT", "OTHER", "VERSION"):
            subprocess.run([cc, "-shared", "-nostdlib", "-o", str(tmp / "ld.so")] +
                           ([f"-Wa,--defsym,{bad}=1"] if bad else []) + [str(tmp / "r.s")], check=True)
            rtld[bad] = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "ld.so"),
                                        "--lib", str(tmp / "libm.so"), "--inserted", "__tls_get_addr",
                                        "__tls_get_addr", "resize"], capture_output=True, text=True)
        (tmp / "mx.s").write_text(RTLD_MUTEX)
        (tmp / "pt.s").write_text(PTHREAD)
        (tmp / "pt.map").write_text(PTHREAD_VERSION)
        subprocess.run([cc, "-shared", "-nostdlib", f"-Wl,--version-script={tmp / 'pt.map'}", "-o",
                        str(tmp / "libpt.so"), str(tmp / "pt.s")], check=True)
        mutex = {}
        for bad in (False, "BAD", "ALIAS", "OTHER"):
            subprocess.run([cc, "-shared", "-nostdlib", "-o", str(tmp / "ldm.so")] +
                           ([f"-Wa,--defsym,{bad}=1"] if bad else []) + [str(tmp / "mx.s")], check=True)
            mutex[bad] = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "ldm.so"),
                                         "--lib", str(tmp / "libpt.so"), "__tls_get_addr"],
                                        capture_output=True, text=True)
        (tmp / "v.s").write_text(VERSIONED)
        (tmp / "v.map").write_text(VERSIONS)
        (tmp / "u.s").write_text(USER)
        subprocess.run([cc, "-shared", "-nostdlib", f"-Wl,--version-script={tmp / 'v.map'}", "-o",
                        str(tmp / "libv.so"), str(tmp / "v.s")], check=True)
        subprocess.run([cc, "-shared", "-nostdlib", "-o", str(tmp / "libu.so"), str(tmp / "u.s"),
                        str(tmp / "libv.so")], check=True)
        versioned = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libu.so"),
                                    "--lib", str(tmp / "libv.so"), "--inserted", "thing", *VERSIONED_EXPECT],
                                   capture_output=True, text=True)
        (tmp / "jt.s").write_text(JUMP_TABLE)
        table = {}
        for variant in (False, "NOCMP", "WRONG", "ENTER", "CMPIMM", "INCDX", "PCMPI", "WTAB", "NOP"):
            subprocess.run([cc, "-shared", "-nostdlib", "-o", str(tmp / "libjt.so")] +
                           ([f"-Wa,--defsym,{variant}=1"] if variant else []) + [str(tmp / "jt.s")], check=True)
            table[variant] = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libjt.so"),
                                             "cmpjt"], capture_output=True, text=True)
        (tmp / "g.s").write_text(GOT_SRC)
        subprocess.run([cc, "-shared", "-nostdlib", "-o", str(tmp / "libg.so"), str(tmp / "g.s")], check=True)
        slot_call = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libg.so"), "got_throw"],
                                   capture_output=True, text=True)
        (tmp / "f.s").write_text(FATAL_SRC)
        subprocess.run([cc, "-shared", "-nostdlib", "-Wl,-Bsymbolic", "-o", str(tmp / "libf.so"),
                        str(tmp / "f.s")], check=True)
        fatal = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libf.so"),
                                "--inserted", "alloc", *FATAL_EXPECT], capture_output=True, text=True)
        nm = subprocess.run(["nm", "-D", "--defined-only", str(tmp / "libf.so")], capture_output=True,
                            text=True, check=True).stdout
        setup = next(int(w[0], 16) for w in (ln.split() for ln in nm.splitlines()) if w[-1] == "cyc_setup")
        depth_runs = [subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libf.so"),
                                      "--depth", routine, "1", *DEPTH_EXPECT, "other_a"],
                                     capture_output=True, text=True)
                      for routine in ("cyc_setup", f"libf.so+{setup:#x}")]
        no_depth = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libf.so"), "cyc_alloc"],
                                  capture_output=True, text=True)
        counted = subprocess.run([sys.executable, "-I", str(TOOL), "--lib", str(tmp / "libf.so"),
                                  "--count-fatal-paths", "--inserted", "spin_step", "alloc"],
                                 capture_output=True, text=True)
    lines = {}
    for line in fatal.stdout.splitlines():
        f = line.split()
        if len(f) == 3 and f[0].startswith("stack"):
            lines[f[1]] = (int(f[2]), f[0])
        elif len(f) == 2 and f[0].startswith("inserted"):
            lines["inserted"] = (int(f[1]), f[0])
    got = {}
    for line in run.stdout.splitlines() + ["v" + l for l in versioned.stdout.splitlines()]:
        f = line.split()
        if len(f) == 3 and f[0] == "vstack":
            got["v:" + f[1]] = int(f[2])
        f = line.split()
        if len(f) == 3 and f[0] == "stack":
            got[f[1]] = int(f[2])
        elif len(f) == 2 and f[0] == "inserted":
            got["inserted"] = int(f[1])
    failures = []
    for name, want in EXPECT.items():
        if got.get(name) != want:
            failures.append(f"{name}: expected {want}, got {got.get(name)}")
        if want is None and f"{name}: unknown: " not in run.stderr:
            failures.append(f"{name}: no unknown reason on stderr")
    for name, reason in REASONS.items():
        line = next((l for l in run.stderr.splitlines() if l.startswith(f"stack_summary: {name}: ")), "")
        if reason not in line:
            failures.append(f"{name}: reason should contain '{reason}': {line}")
    for name, want in VERSIONED_EXPECT.items():
        if got.get("v:" + name) != want:
            failures.append(f"{name} (two versions, the default one): expected {want}, got {got.get('v:' + name)}")
    for name, want in FATAL_EXPECT.items():
        if lines.get(name) != want:
            failures.append(f"{name} (fatal path): expected {want}, got {lines.get(name)}")
    if lines.get("inserted") != (FATAL_EXPECT["alloc"][0], "inserted-nonfatal"):
        failures.append(f"inserted (fatal path): got {lines.get('inserted')}")
    # Index 14 (a = 0, b = 15) reaches the target that takes 512 bytes (+ 128).
    for variant in (False, "NOP"):
        if "stack cmpjt 640" not in table[variant].stdout.splitlines():
            failures.append(f"cmpjt ({variant}): the table jump should be bounded: "
                            f"{table[variant].stdout.strip()} {table[variant].stderr.strip()}")
    for variant, why in (("NOCMP", "which is no instruction of the function"),
                         ("WRONG", "which is no instruction of the function"),
                         ("ENTER", "enters the index computation"),
                         ("CMPIMM", "'cmp $0x3,%edx'"),
                         ("INCDX", "'dec %edx'"),
                         ("PCMPI", "'pcmpistri"),
                         ("WTAB", "is in a writable section")):
        if "stack cmpjt" in table[variant].stdout or why not in table[variant].stderr:
            failures.append(f"cmpjt ({variant}): should be unknown ({why}): {table[variant].stderr.strip()}")
    if "stack-nonfatal got_throw 216" not in slot_call.stdout.splitlines() or \
            "throws got_throw" not in slot_call.stdout.splitlines():
        failures.append(f"got_throw: a call through a slot of a routine that cannot return ends the path: "
                        f"{slot_call.stdout.strip()} {slot_call.stderr.strip()}")
    for name in ("calls_throw", "calls_wrapped_throw"):
        if f"throws {name}" not in fatal.stdout.splitlines():
            failures.append(f"{name}: a routine that throws before std::terminate is no fatal-error path "
                            "(no `throws` line)")
    if "not_handler: unknown: indirect call" not in fatal.stderr:
        failures.append("not_handler: an indirect call that is not the new handler should be unknown")
    if "stack-nonfatal" in counted.stdout or "alloc: unknown: " not in counted.stderr or \
            "recursive" not in counted.stderr:
        failures.append("--count-fatal-paths: alloc should be unknown (the message routine recurses)")
    for aug, want in ((b"zRX", ["lp_deep: unknown: lp_deep: its exception table cannot be read", "stack framed"]),
                      (b"zXR", ["lp_deep: unknown: libb.so: an unwind entry of a CIE with augmentation 'zXR'",
                                "framed: unknown: libb.so: an unwind entry"])):
        for w in want:
            if w not in broken[aug].stdout + broken[aug].stderr:
                failures.append(f"augmentation {aug.decode()}: no '{w}': {broken[aug].stdout + broken[aug].stderr}")
    for routine, run_d in zip(("cyc_setup", "address form"), depth_runs):
        seen = {}
        for line in run_d.stdout.splitlines():
            f = line.split()
            if len(f) == 3 and f[0].startswith("stack"):
                seen[f[1]] = (int(f[2]), f[0])
        if seen != DEPTH_EXPECT:
            failures.append(f"--depth {routine} 1: expected {DEPTH_EXPECT}, got {seen}")
        if not any(ln.startswith("depth ") and ln.endswith(" 1") for ln in run_d.stdout.splitlines()):
            failures.append(f"--depth {routine} 1: no depth line")
        if "other_a: unknown: " not in run_d.stderr or "recursive" not in run_d.stderr:
            failures.append(f"--depth {routine} 1: other_a's cycle should stay recursive")
    if "cyc_alloc: unknown: " not in no_depth.stderr or "recursive" not in no_depth.stderr:
        failures.append("without --depth, cyc_alloc should be unknown (recursive)")
    # A function whose walk reaches the unwinder gets a `throws` line.
    throws = {l.split()[1] for l in run.stdout.splitlines() if l.startswith("throws ")}
    if throws != THROWS:
        failures.append(f"throws lines: expected {sorted(THROWS)}, got {sorted(throws)}")
    if "inserted: unknown: thrower: it may throw" not in thrown.stderr:
        failures.append(f"an inserted routine that throws should make `inserted` unknown: {thrown.stderr}")
    # 8 + 8 + max(64 + 128, 200 + 128), with the -rtldmalloc keyword.
    # resize: 8 + 8 + max(32 + 128, 300 + 128), through the realloc hook.
    for want in ("stack-rtldmalloc __tls_get_addr 344", "inserted-rtldmalloc 344", "stack-rtldmalloc resize 444"):
        if want not in rtld[False].stdout.splitlines():
            failures.append(f"__rtld_malloc: no '{want}': {rtld[False].stdout}{rtld[False].stderr}")
    for bad, why in (("BAD", "the store into __rtld_malloc at ld.so+"),
                     ("JOIN", "the store into __rtld_malloc at ld.so+"),
                     ("TAKEN", "the address of __rtld_malloc is taken at ld.so+"),
                     ("RELOC", "a relocation holds the address of __rtld_malloc"),
                     ("INIT", "__rtld_malloc does not start as zero"),
                     ("OTHER", "not one routine that also looks up free"),
                     ("VERSION", "names the symbol versions ['GLIBC_2.99'], not GLIBC_2.2.5 alone")):
        if why not in rtld[bad].stderr or \
                any(l.startswith(("stack", "inserted")) for l in rtld[bad].stdout.splitlines()):
            failures.append(f"__rtld_malloc ({bad}): should be unknown: {rtld[bad].stdout}{rtld[bad].stderr}")
    # 8 + max(128, 8 + max(128, 300 + 128), 8 + max(128, 100 + 128)).
    if "stack-rtldmutex __tls_get_addr 444" not in mutex[False].stdout.splitlines():
        failures.append(f"rtld mutex hooks: {mutex[False].stdout}{mutex[False].stderr}")
    for bad, why in (("BAD", "the store into rtld's mutex hook at ldm.so+"), ("ALIAS", "is used by 'lea"),
                     ("OTHER", "indirect call through a slot that is no import")):
        if why not in mutex[bad].stderr or any(l.startswith("stack") for l in mutex[bad].stdout.splitlines()):
            failures.append(f"rtld mutex hooks ({bad}): should be unknown ({why}): "
                            f"{mutex[bad].stdout}{mutex[bad].stderr}")
    if versioned.returncode != 0:
        failures.append(f"versioned run: exit code {versioned.returncode}: {versioned.stderr}")
    if got.get("inserted") != EXPECT["framed"]:
        failures.append(f"inserted: expected {EXPECT['framed']}, got {got.get('inserted')}")
    if run.returncode != 1:
        failures.append(f"exit code {run.returncode}, expected 1 (some unknown)")
    for f in failures:
        print("FAIL", f)
    if failures:
        print(run.stdout + run.stderr + versioned.stdout + versioned.stderr + fatal.stdout + fatal.stderr +
              counted.stdout + counted.stderr)
        return 1
    print(f"check_stack_summary: {len(EXPECT) + len(VERSIONED_EXPECT) + len(FATAL_EXPECT) + len(DEPTH_EXPECT)} functions as expected")
    return 0


if __name__ == "__main__":
    sys.exit(main())
