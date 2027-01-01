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

EXPECT = {
    "leaf": 128,
    "framed": 8 + 32 + 8 + 128,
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
}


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
    if versioned.returncode != 0:
        failures.append(f"versioned run: exit code {versioned.returncode}: {versioned.stderr}")
    if got.get("inserted") != EXPECT["framed"]:
        failures.append(f"inserted: expected {EXPECT['framed']}, got {got.get('inserted')}")
    if run.returncode != 1:
        failures.append(f"exit code {run.returncode}, expected 1 (some unknown)")
    for f in failures:
        print("FAIL", f)
    if failures:
        print(run.stdout + run.stderr + versioned.stdout + versioned.stderr)
        return 1
    print(f"check_stack_summary: {len(EXPECT) + len(VERSIONED_EXPECT)} functions as expected")
    return 0


if __name__ == "__main__":
    sys.exit(main())
