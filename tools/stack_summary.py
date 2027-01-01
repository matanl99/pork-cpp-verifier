#!/usr/bin/env python3
"""Compute a --stack-summary file from installed shared libraries (x86-64 ELF).

For each function asked for, the bound is the stack from its entry until it
returns, counted as SLV-251 counts a function (without the return address
of the call into it):

    bound(f) = max over the instructions i that a path from f's entry
               reaches: off(i) + Z, and off(i) + R + bound(c) at a call of
               c, and off(i) + bound(t) at a jump out to t

with R = 8, the return address a call pushes, and Z = 128, the System V
red zone. off(i) is the stack f has taken when it reaches i: the walk
follows f's control flow from its entry (0) and applies each push, pop
and constant change of %rsp, and %rsp restored from %rbp at the offset
the function's own `mov %rsp,%rbp` gave %rbp. Paths that meet with
different offsets make the bound unknown; so does a ret with stack still
taken (a return to a pushed address). Code no path reaches counts
nothing. A call of a function that cannot return (no path from its entry
reaches a ret, or a jump out to one that can) does not continue past the
call. A cycle of jumps, each taken with %rsp at its function's entry
value (a helper that pops its frame and jumps back), is a loop, not
recursion. Calls are followed through the
libraries read: direct calls, the PLT and the GOT. A function without a
dynamic symbol (a static function, a cold part) is found by its range in
the unwind table (.eh_frame). An IFUNC is bounded by the largest bound of
the implementations its resolver can return: the functions whose address
the resolver takes (lea), or loads from the GOT. A jump into the middle of
another function (code that hand-written routines share) counts that whole
function.

A computed jump `jmp *%R` is followed when straight-line code above it,
which no jump enters, builds R as a base taken with `lea X(%rip)` plus an
index bounded by `and $m` and shifted by a constant, using only
instructions that write nothing but their last operand: every target
base + k << s, k = 0..m, shall be an instruction of the function, and is
treated as a jump inside it.

A function pointer passed as an argument is followed: the walk knows
which registers hold the address of a function (`lea f(%rip)`, a copy, a
join of paths) or zero, passes the argument registers into a call or
jump, and bounds `call *%R` or `jmp *%R` by every function R may hold (a
zero runs no code). A call forgets the caller-saved registers; an
instruction that may write a register it does not name forgets them all.

A bound is unknown when the walk reaches an indirect call or jump other
than through the GOT, a register known to hold functions or such a
computed jump, a function it cannot find, recursion (also on a path
that only ends the program, such as glibc's fatal error message), an IFUNC resolver that calls or jumps out, a
write of %rsp other than push, pop, leave and constant adjustments, a
push or decrease of %rsp that a backward jump can repeat (a loop), or
code that runs on past the end of its function. The
function is then left out of the file and the reason goes to stderr.

The numbers belong to the libraries read, with their build: compute the
file again for another libc or libstdc++.
"""
import argparse
import bisect
import re
import subprocess
import sys

R = 8
Z = 128

DEFAULT_NAMES = [
    "_Znwm", "_Znam", "_ZdlPv", "_ZdlPvm", "_ZdaPv", "_ZdaPvm",
    "_ZSt21__glibcxx_assert_failPKciS0_S0_",
    "_ZSt20__throw_length_errorPKc", "_ZSt19__throw_logic_errorPKc",
    "_ZSt17__throw_bad_allocv", "_ZSt28__throw_bad_array_new_lengthv",
    "_ZSt20__throw_out_of_rangePKc",
    "malloc", "free", "memcpy", "memmove", "memset", "memcmp", "strlen",
]
DEFAULT_INSERTED = ["memcpy", "memmove", "memset", "__stack_chk_fail"]
# The names of each general-purpose register at every width.
ALIASES = {}
for r in ("ax", "bx", "cx", "dx"):
    ALIASES["r" + r] = {"%r" + r, "%e" + r, "%" + r, "%" + r[0] + "l", "%" + r[0] + "h"}
for r in ("si", "di", "bp", "sp"):
    ALIASES["r" + r] = {"%r" + r, "%e" + r, "%" + r, "%" + r + "l"}
for n in range(8, 16):
    ALIASES[f"r{n}"] = {f"%r{n}", f"%r{n}d", f"%r{n}w", f"%r{n}b"}
# Instructions that write only their last operand (and flags): the ones a
# computed jump's index may pass unchanged, when that operand is another
# register or memory. Anything else in the window makes the jump unknown.
PLAIN = ("mov", "movz", "movs", "movup", "movap", "movdq", "movq", "movd", "movl", "vmov", "lea",
         "and", "or", "xor", "add", "sub", "shl", "sal", "shr", "sar", "cmp", "test", "nop",
         "prefetch", "pxor", "por", "pand", "vpxor", "vpor", "vpand")

# Data an IFUNC resolver may read without it being an implementation:
# glibc's CPU feature record.
RESOLVER_DATA = ("_rtld_global_ro",)
PREFIXES = ("notrack", "bnd", "addr32", "lock", "data16", "cs", "ds")
# A repeat prefix stays on the mnemonic (`rep-movsb`): it changes what the
# instruction writes.
REPEATS = ("rep", "repz", "repnz", "repe", "repne")
# 64-bit register of each name (%edx and %dl write %rdx).
FAMILY = {}
for _r in "abcd":
    for _n in (f"%r{_r}x", f"%e{_r}x", f"%{_r}x", f"%{_r}l", f"%{_r}h"):
        FAMILY[_n] = f"%r{_r}x"
for _r in ("si", "di", "bp", "sp"):
    for _n in (f"%r{_r}", f"%e{_r}", f"%{_r}", f"%{_r}l"):
        FAMILY[_n] = f"%r{_r}"
for _k in range(8, 16):
    for _n in (f"%r{_k}", f"%r{_k}d", f"%r{_k}w", f"%r{_k}b"):
        FAMILY[_n] = f"%r{_k}"
# Instructions that write their last operand only, besides plain().
LAST_ONLY = ("cmov", "set", "inc", "dec", "neg", "not", "bsf", "bsr", "tzcnt", "lzcnt", "popcnt", "bswap",
             "movabs")
# A register known to be zero (a null function pointer).
NULL = ("null", None, 0)
ARGUMENT_REGISTERS = ("%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9")
CALLER_SAVED = ("%rax", "%rcx", "%rdx", "%rsi", "%rdi", "%r8", "%r9", "%r10", "%r11")
# Instructions that write no general register.
NO_REGISTER_WRITE = ("cmp", "cmpb", "cmpw", "cmpl", "cmpq", "test", "testb", "testw", "testl", "testq",
                     "bt", "btl", "btq", "nop", "nopw", "nopl", "endbr64", "endbr32", "ud2", "hlt",
                     "pause", "lfence", "mfence", "sfence")
DEFAULT_LIBS = ("libstdc++.so.6", "libc.so.6", "libgcc_s.so.1", "libm.so.6")


def run(*cmd, check=True):
    return subprocess.run(cmd, check=check, capture_output=True, text=True).stdout


def plain(op):
    """op writes only its last operand and the flags (not a string, exchange or
    repeated instruction, which write registers they do not name)."""
    return op.startswith(PLAIN) and not op.startswith(("cmpxchg", "xadd")) and \
        not re.match(r"(movs|stos|lods|scas|cmps|ins|outs)[bwlq]?$", op)


def operands(args):
    """The operands of an instruction, without objdump's `# address <symbol>` note."""
    return args.split("#", 1)[0].strip()


def signed(value):
    return value - (1 << 64) if value >= 1 << 63 else value


class Unknown(Exception):
    pass


class Library:
    def __init__(self, path):
        self.path = path
        self.short = path.rsplit("/", 1)[-1]
        self.functions = {}  # start -> name
        self.size_at = {}    # start -> size
        # Exported functions: "name@version" -> start, and the bare name ->
        # start of its default version (`name@@version`, or an unversioned
        # name), which is what a program links against.
        self.exports = {}
        self.objects = set()  # exported data names, bare
        self.ifuncs = set()  # starts of IFUNC resolvers
        for line in run("readelf", "-W", "--dyn-syms", path).splitlines():
            f = line.split()
            if len(f) < 8 or f[6] == "UND":
                continue
            if f[3] == "OBJECT":
                self.objects.add(f[7].split("@")[0])
            if f[3] not in ("FUNC", "IFUNC"):
                continue
            full, addr = f[7], int(f[1], 16)
            base, default = full.split("@")[0], "@" not in full or "@@" in full
            self.functions.setdefault(addr, base)
            self.size_at[addr] = max(self.size_at.get(addr, 0), int(f[2], 0))
            if "@" in full:
                self.exports[base + "@" + full.split("@")[-1]] = addr
            if default:
                self.exports[base] = addr
            if f[3] == "IFUNC":
                self.ifuncs.add(addr)
        # readelf exits 1 on some warnings while printing every FDE.
        for line in run("readelf", "-W", "--debug-dump=frames", path, check=False).splitlines():
            m = re.search(r"FDE cie=\S+ pc=([0-9a-f]+)\.\.([0-9a-f]+)", line)
            if m:
                lo, hi = int(m.group(1), 16), int(m.group(2), 16)
                self.functions.setdefault(lo, f"{self.short}+{lo:#x}")
                self.size_at[lo] = max(self.size_at.get(lo, 0), hi - lo)
        # GOT slots: address -> ("import", "name@version" or "name") or
        # ("ifunc", resolver start); the PLT's imports by bare name.
        self.slots = {}
        self.plt = {}
        for line in run("readelf", "-W", "-r", path).splitlines():
            f = line.split()
            if len(f) >= 5 and ("GLOB_DAT" in f[2] or "JUMP_SLOT" in f[2]):
                name = f[4].replace("@@", "@")
                self.slots[int(f[0], 16)] = ("import", name)
                if "JUMP_SLOT" in f[2]:
                    base = name.split("@")[0]
                    self.plt[base] = name if self.plt.get(base, name) == name else None
            elif len(f) >= 4 and "IRELATIVE" in f[2]:
                self.slots[int(f[0], 16)] = ("ifunc", int(f[3], 16))
        self.code = {}

    def containing(self, addr):
        """The start of the function whose range holds addr, or None."""
        if not hasattr(self, "starts"):
            self.starts = sorted(self.size_at)
        i = bisect.bisect_right(self.starts, addr) - 1
        while i >= 0:
            lo = self.starts[i]
            if lo < addr < lo + self.size_at[lo] and lo not in self.ifuncs:
                return lo
            if addr - lo > 1 << 20:
                return None
            i -= 1
        return None

    def branch_targets(self):
        """Every direct jump and call target in the library's code."""
        if not hasattr(self, "targets"):
            out = run("objdump", "-d", "--no-show-raw-insn", "-M", "att", "--wide", self.path)
            self.targets = {int(m.group(1), 16) for m in
                            re.finditer(r"\t(?:\w+ )*(?:j\w+|call\w*)\s+([0-9a-f]+) <", out)}
        return self.targets

    def name(self, addr):
        return self.functions.get(addr, f"{self.short}+{addr:#x}")

    def disassemble(self, addr):
        if addr in self.code:
            return self.code[addr]
        size = self.size_at.get(addr, 0)
        if size == 0:
            raise Unknown(f"{self.name(addr)} has no known size")
        out = run("objdump", "-d", "--no-show-raw-insn", "-M", "att", "--wide",
                  f"--start-address={addr:#x}", f"--stop-address={addr + size:#x}", self.path)
        ins = []
        for line in out.splitlines():
            m = re.match(r"\s*([0-9a-f]+):\s+(.*)$", line)
            if not m:
                continue
            words = m.group(2).split(None, 1)
            while words and words[0] in REPEATS and len(words) > 1:
                inner = words[1].split(None, 1)
                # `repz ret` and the like: the prefix does nothing there.
                keep = not inner[0].startswith(("ret", "j", "call"))
                words = [(words[0] + "-" if keep else "") + inner[0]] + inner[1:]
            while words and words[0] in PREFIXES:
                words = words[1].split(None, 1) if len(words) > 1 else []
            if words:
                ins.append((int(m.group(1), 16), words[0], words[1].strip() if len(words) > 1 else ""))
        self.code[addr] = ins
        return ins


class Walker:
    def __init__(self, libs):
        self.libs = libs
        self.memo = {}
        self.stack = []  # (key, entered by a jump) of the functions being walked
        self.open_heads = set()  # heads of jump cycles that are still being walked
        self.returning = {}  # (path, addr, entry) -> whether it can return

    def export(self, name):
        """name is "base@version" (an import) or a bare name (its default version)."""
        for lib in self.libs:
            if name in lib.exports:
                return lib, lib.exports[name]
        raise Unknown(f"{name} is in none of the libraries read")

    def target(self, lib, ins, start, end):
        """Where a call or jump goes: ("fn", lib, addr), ("ifunc", lib, resolver),
        ("import", name), or None for a jump inside the function."""
        addr, op, args = ins
        m = re.match(r"\*-?0x[0-9a-f]+\(%rip\)\s+#\s*([0-9a-f]+)", args)
        if m:
            slot = lib.slots.get(int(m.group(1), 16))
            if slot is None:
                raise Unknown(f"indirect {op} through a slot that is no import, at {lib.short}+{addr:#x}")
            return ("import", slot[1]) if slot[0] == "import" else ("ifunc", lib, slot[1])
        if args.startswith("*"):
            raise Unknown(f"indirect {op} at {lib.short}+{addr:#x}")
        m = re.match(r"([0-9a-f]+)\s+<([^>]+)>", args)
        if not m:
            raise Unknown(f"{op} with operand '{args}' at {lib.short}+{addr:#x}")
        to, label = int(m.group(1), 16), m.group(2)
        if start <= to < end and op.startswith("j"):
            return None
        plt = re.match(r"\*ABS\*\+0x([0-9a-f]+)@plt$", label)
        if plt:
            return ("ifunc", lib, int(plt.group(1), 16))
        plt = re.match(r"([^@+]+)@plt$", label)
        if plt:
            name = lib.plt.get(plt.group(1), plt.group(1))
            if name is None:
                raise Unknown(f"the PLT imports several versions of {plt.group(1)}, at {lib.short}+{addr:#x}")
            return ("import", name)
        if to in lib.functions:
            return ("ifunc", lib, to) if to in lib.ifuncs else ("fn", lib, to)
        # Into the middle of another function (code that hand-written
        # routines share): the whole of that function, which holds every
        # path from there.
        inside = lib.containing(to)
        if inside is not None:
            return ("fn", lib, inside, to)
        raise Unknown(f"{op} to {label}, which is in no known function, at {lib.short}+{addr:#x}")

    def bound_of(self, where, jump=False, args=None):
        """args: the argument registers that hold a known set of functions
        at the call or jump ({"%rdx": {("fn", lib, addr), ...}})."""
        if where[0] == "import":
            lib, addr = self.export(where[1])
            return self.bound_of(("ifunc", lib, addr) if addr in lib.ifuncs else ("fn", lib, addr), jump, args)
        if where[0] == "ifunc":
            return max(self.bound_of(c, jump, args) for c in self.candidates(where[1], where[2]))
        return self.bound(where[1], where[2], jump, args, where[3] if len(where) > 3 else None)

    def candidates(self, lib, resolver):
        found = []
        code = lib.disassemble(resolver)
        start, end = resolver, resolver + lib.size_at[resolver]
        for ins in code:
            addr, op, args = ins
            if op.startswith(("call", "j")) and self.target(lib, ins, start, end) is not None:
                raise Unknown(f"the IFUNC resolver {lib.name(resolver)} calls or jumps out")
            m = re.search(r"\(%rip\),%\w+\s+#\s*([0-9a-f]+)", args)
            if not m:
                continue
            at = int(m.group(1), 16)
            slot = lib.slots.get(at)
            if op.startswith("lea") and at in lib.functions:
                found.append(("fn", lib, at))
            elif op.startswith("lea"):
                # Possibly a table of implementations: their set is not known.
                raise Unknown(f"the IFUNC resolver {lib.name(resolver)} takes the address of data at {at:#x}")
            elif slot is not None and slot[0] == "import" and \
                    any(slot[1] in other.exports for other in self.libs):
                found.append(("import", slot[1]))
            elif slot is not None and slot[0] == "import" and slot[1].split("@")[0] in RESOLVER_DATA:
                continue
            else:
                raise Unknown(f"the IFUNC resolver {lib.name(resolver)} loads '{op} {args}', "
                              "which may be an implementation")
        if not found:
            raise Unknown(f"no implementation found for the IFUNC resolver {lib.name(resolver)}")
        return found

    @staticmethod
    def written(ins):
        """The last operand when it is a register, else None."""
        last = ins[2].split("#", 1)[0].rsplit(",", 1)[-1].strip()
        return last if last.startswith("%") else None

    def computed_targets(self, lib, code, i, start, end):
        """The targets of `jmp *%R` at code[i]: R = base + (index << s), with
        base taken by `lea X(%rip)`, the index bounded by `and $m` (0..m), in
        straight-line code above the jump that writes R and the registers
        it is built from only by those instructions. Every target shall be an
        instruction of this function. Else unknown."""
        at, op, args = code[i]
        m = re.match(r"\*(%\w+)$", args)
        reg = next((k for k, v in ALIASES.items() if m and m.group(1) in v), None)
        if reg is None:
            raise Unknown(f"indirect {op} at {lib.short}+{at:#x}")
        base = scale = mask = None
        base_reg = None
        j = i - 1
        while j >= 0:
            if mask is not None and (base is not None or base_reg is None):
                break  # the index is bounded and the base known: the window starts here
            a2, o2, args2 = code[j]
            dest = self.written(code[j])
            touches = {r for r, v in ALIASES.items() if dest in v}
            if o2.startswith("j"):
                j -= 1
                continue  # a branch out: the fall-through is straight-line
            if not plain(o2):
                # It may write registers it does not name (mul, rep, syscall, ...).
                raise Unknown(f"the index of the jump at {lib.short}+{at:#x} may change at "
                              f"{lib.short}+{a2:#x} ('{o2} {args2}')")
            if base_reg is not None and base_reg in touches and base is None:
                mm = re.match(r"lea\s*$", o2) and re.match(r"-?0x[0-9a-f]+\(%rip\),%\w+\s+#\s*([0-9a-f]+)", args2)
                if not mm:
                    raise Unknown(f"the base of the jump at {lib.short}+{at:#x} is set by '{o2} {args2}'")
                base = int(mm.group(1), 16)
            elif reg in touches and mask is None:
                src = args2.rsplit(",", 1)[0].strip()
                if o2.startswith("add") and base_reg is None and src.startswith("%") and scale is None and mask is None:
                    base_reg = next((k for k, v in ALIASES.items() if src in v), None)
                    if base_reg is None or base_reg == reg:
                        raise Unknown(f"the jump at {lib.short}+{at:#x} adds '{src}'")
                elif o2.startswith(("shl", "sal")) and scale is None and mask is None and src.startswith("$"):
                    scale = 1 << int(src[1:], 0)
                elif o2.startswith("and") and mask is None and src.startswith("$"):
                    mask = signed(int(src[1:], 0))
                    if mask < 0 or not dest.startswith(("%e", "%r")) or dest.endswith(("w", "b")):
                        raise Unknown(f"the index mask at {lib.short}+{a2:#x} does not bound the register")
                    if base is not None or base_reg is None:
                        break
                    j -= 1
                    continue
                else:
                    raise Unknown(f"the index of the jump at {lib.short}+{at:#x} is set by '{o2} {args2}'")
            j -= 1
        if base is None or mask is None:
            raise Unknown(f"indirect {op} at {lib.short}+{at:#x} is not base + bounded index")
        if mask > 4096:
            raise Unknown(f"the index of the jump at {lib.short}+{at:#x} has {mask + 1} values")
        starts = {c[0] for c in code}
        targets = [base + k * (scale or 1) for k in range(mask + 1)]
        for t in targets:
            if not (start <= t < end) or t not in starts:
                raise Unknown(f"the jump at {lib.short}+{at:#x} can reach {t:#x}, which is no instruction "
                              "of the function")
        return targets, code[j][0] if j >= 0 else start

    def bound(self, lib, addr, jump=False, args=None, entry=None):
        """The bound of the function at addr, entered at entry (default: its
        start) with the argument registers args."""
        entry = addr if entry is None else entry
        frozen = frozenset((r, frozenset((w[0], w[1].path if w[1] else None, w[2]) for w in ws))
                           for r, ws in (args or {}).items())
        key = (lib.path, addr, entry)
        if (key, frozen) in self.memo:
            return self.memo[(key, frozen)]
        name = lib.name(addr) if entry == addr else f"{lib.name(addr)}+{entry - addr:#x}"
        keys = [k for k, _, _ in self.stack]
        if key in keys:
            # Hand-written routines jump into each other's code, and a
            # helper may pop its frame and jump back (a tail call). A cycle
            # of jumps each taken with %rsp at its entry value adds nothing:
            # each member's other exits are counted where it is walked.
            # Anything else (a call in the cycle, a jump with a frame still
            # on the stack) is recursion.
            cycle = self.stack[keys.index(key):]
            if jump and all(j for _, j, _ in cycle[1:]) and all(d[0] == 0 for _, _, d in cycle):
                self.open_heads.add(key)
                return 0
            raise Unknown(f"{name} is recursive")
        heads_before = set(self.open_heads)
        departure = [0]  # the offset of the call or jump being followed
        self.stack.append((key, jump, departure))
        try:
            result = self.walk(lib, addr, entry, name, args or {}, departure)
        finally:
            self.stack.pop()
        self.open_heads.discard(key)
        # A result that leaned on an open cycle is complete only at its head.
        if not (self.open_heads - heads_before):
            self.memo[(key, frozen)] = result
        return result

    def walk(self, lib, addr, entry, name, args, departure):
        """bound = max over the instructions reached of off + Z, of
        off + R + bound(callee) at a call and of off + bound(target) at a
        jump out, where off is the stack the function has taken at that
        instruction (abstract interpretation over its control flow)."""
        code = lib.disassemble(addr)
        start, end = addr, addr + lib.size_at[addr]
        index = {ins[0]: i for i, ins in enumerate(code)}
        if entry not in index:
            raise Unknown(f"{name}: no instruction starts at the entry")
        # The state at an instruction: (off, rbp, regs). rbp is the offset
        # %rbp holds when this function set it from %rsp, else None; regs
        # maps a register to the set of functions it may hold.
        states = {index[entry]: (0, None, dict(args))}
        work = [index[entry]]
        best = 0

        def meet(i, state, at):
            if i >= len(code):
                raise Unknown(f"{name}: runs on past its end, at {lib.short}+{at:#x}")
            if i not in states:
                states[i] = state
                work.append(i)
                return
            off, rbp, regs = states[i]
            if off != state[0]:
                if code[i][0] <= at and state[0] > off:
                    raise Unknown(f"{name}: the stack grows in a loop, at {lib.short}+{at:#x}")
                raise Unknown(f"{name}: paths with different stack offsets meet at {lib.short}+{code[i][0]:#x}")
            joined = {r: regs[r] | state[2][r] for r in regs if r in state[2]}
            new = (off, rbp if rbp == state[1] else None, joined)
            if new != states[i]:
                states[i] = new
                work.append(i)

        while work:
            i = work.pop()
            off, rbp, regs = states[i]
            at, op, operands = code[i]
            best = max(best, off + Z)
            regs = dict(regs)
            nxt = [i + 1]
            if op.startswith("ret"):
                if off != 0:
                    raise Unknown(f"{name}: ret with {off} bytes on the stack (a return to a pushed "
                                  f"address), at {lib.short}+{at:#x}")
                continue
            if op.startswith("call") or op.startswith("j"):
                targets = self.indirect(lib, code[i], regs, name)
                computed = []
                if targets == "computed":
                    # A computed jump inside the function (base + bounded index).
                    computed, targets, local = self.computed(lib, code, i, start, end, name), [], False
                elif targets is None:
                    where = self.target(lib, code[i], start, end)
                    targets = [where] if where is not None else []
                    local = where is None
                else:
                    local = False
                passed = {r: ws for r, ws in regs.items() if r in ARGUMENT_REGISTERS}
                departure[0] = off
                if op.startswith("call"):
                    for w in targets:
                        best = max(best, off + R + self.bound_of(w, False, passed))
                    for r in CALLER_SAVED:
                        regs.pop(r, None)
                    # After a call that cannot return comes other code.
                    if any(self.can_return(w) for w in targets):
                        for k in nxt:
                            meet(k, (off, rbp, regs), at)
                    continue
                for w in targets:
                    best = max(best, off + self.bound_of(w, True, passed))
                conditional = op not in ("jmp", "jmpq")
                for to in computed + ([int(operands.split()[0], 16)] if local else []):
                    if to not in index:
                        raise Unknown(f"{name}: jump into the middle of an instruction, at {lib.short}+{at:#x}")
                    meet(index[to], (off, rbp, regs), at)
                if conditional:
                    for k in nxt:
                        meet(k, (off, rbp, regs), at)
                continue
            off, rbp = self.stack_effect(lib, code[i], off, rbp, name)
            self.register_effect(lib, code[i], regs)
            for k in nxt:
                meet(k, (off, rbp, regs), at)
        return best

    def can_return(self, where):
        """Whether a call of where can return: some path from its entry
        reaches a ret, a jump out to a function that can return, or
        something the walk cannot follow. A function being decided, or one
        whose code cannot be read, counts as able to return; so does every
        IFUNC implementation. Only the answer "cannot" removes a path."""
        try:
            if where[0] == "import":
                lib, addr = self.export(where[1])
                where = ("ifunc", lib, addr) if addr in lib.ifuncs else ("fn", lib, addr)
            if where[0] == "ifunc":
                return True
            lib, addr = where[1], where[2]
            entry = where[3] if len(where) > 3 else addr
            key = (lib.path, addr, entry)
            if key in self.returning:
                return self.returning[key]
            self.returning[key] = True  # while it is being decided
            code = lib.disassemble(addr)
            start, end = addr, addr + lib.size_at[addr]
            index = {ins[0]: i for i, ins in enumerate(code)}
            seen, work, result = set(), [index[entry]], False
            while work and not result:
                i = work.pop()
                if i >= len(code):
                    result = True  # runs on past its end
                    continue
                if i in seen:
                    continue
                seen.add(i)
                at, op, operands = code[i]
                if op.startswith(("ret", "iret", "sysret")) or operands.startswith("*"):
                    result = True
                elif op.startswith("call"):
                    if self.can_return(self.target(lib, code[i], start, end)):
                        work.append(i + 1)
                elif op.startswith("j"):
                    where = self.target(lib, code[i], start, end)
                    if where is None:
                        work.append(index[int(operands.split()[0], 16)])
                    elif self.can_return(where):
                        result = True
                    if op not in ("jmp", "jmpq"):
                        work.append(i + 1)
                else:
                    work.append(i + 1)
            self.returning[key] = result
            return result
        except (Unknown, KeyError, ValueError):
            return True

    def computed(self, lib, code, i, start, end, name):
        """The targets of the computed jump at code[i] (computed_targets),
        when no jump enters the straight-line code its index needs."""
        targets, first = self.computed_targets(lib, code, i, start, end)
        last = code[i][0]
        entries = set(lib.branch_targets())
        for ins in code:
            if ins[1].startswith("j") and re.match(r"\*%\w+$", ins[2]) and ins[0] != last:
                try:
                    entries.update(self.computed_targets(lib, code, code.index(ins), start, end)[0])
                except Unknown:
                    pass  # unknown where it is reached; then the walk stops there
        entries.update(targets)
        if any(first < e <= last for e in entries):
            raise Unknown(f"{name}: a jump enters the index computation before {lib.short}+{last:#x}")
        return targets

    def indirect(self, lib, ins, regs, name):
        """The targets of `call *%reg` or `jmp *%reg` when reg holds a known
        set of functions; "computed" for another `jmp *%reg` (computed);
        None for any other call or jump."""
        at, op, operands = ins
        m = re.match(r"\*(%\w+)$", operands)
        if not m:
            return None
        reg = FAMILY.get(m.group(1))
        if reg not in regs:
            if op.startswith("j"):
                return "computed"
            raise Unknown(f"indirect {op} at {lib.short}+{at:#x}")
        # A null pointer runs no code: the call or jump faults.
        return sorted((w for w in regs[reg] if w is not NULL), key=lambda w: (w[1].path, w[2]))

    def stack_effect(self, lib, ins, off, rbp, name):
        """The offset and frame pointer after an instruction other than a
        call, jump or ret."""
        at, op, raw = ins
        args = operands(raw)
        if op.startswith("mov") and args == "%rsp,%rbp":
            return off, off
        restore = self.rbp_restore(ins)
        if restore is not None:
            if rbp is None:
                raise Unknown(f"{name}: %rsp restored from %rbp by '{op} {args}' at {lib.short}+{at:#x}, "
                              "and %rbp is not this function's frame pointer")
            off = rbp + restore
            if op.startswith("leave"):
                off, rbp = off - 8, None
        elif op.startswith("pop"):
            if args == "%rsp":
                raise Unknown(f"%rsp written by 'pop %rsp' at {lib.short}+{at:#x}")
            off -= 8
            if FAMILY.get(args) == "%rbp":
                rbp = None
        else:
            grow = self.growth(lib, ins)
            if grow:
                off += grow
            elif self.writes(ins, "%rsp"):
                off -= self.shrink(ins)
            if self.writes(ins, "%rbp") or (op.startswith("xchg") and "%rbp" in args.split(",")):
                rbp = None
        if off < 0:
            raise Unknown(f"{name}: %rsp above its value at entry, at {lib.short}+{at:#x}")
        return off, rbp

    @staticmethod
    def shrink(ins):
        """The bytes a constant add or lea gives back to the stack."""
        at, op, args = ins
        args = operands(args)
        m = re.match(r"\$(0x[0-9a-f]+|-?\d+),%rsp$", args)
        if m and op.startswith(("sub", "add")):
            value = signed(int(m.group(1), 0))
            return max(value if op.startswith("add") else -value, 0)
        m = re.match(r"(-?0x[0-9a-f]+)?\(%rsp\),%rsp$", args)
        if m and op.startswith("lea"):
            return max(int(m.group(1) or "0", 0), 0)
        return 0

    @staticmethod
    def register_effect(lib, ins, regs):
        """Update which registers hold a known set of functions. Only the
        forms below keep a register's set; anything else forgets it."""
        at, op, raw = ins
        if op in NO_REGISTER_WRITE or op.startswith("push") or op.startswith("prefetch"):
            return
        parts = operands(raw)
        last = parts.rsplit(",", 1)[-1].strip() if parts else ""
        dest = FAMILY.get(last)
        if op.startswith("xchg"):
            for r in parts.split(","):
                regs.pop(FAMILY.get(r.strip()), None)
            return
        # Also writing only the last operand: these forms (imul with two or
        # three operands; one-operand imul writes %rdx:%rax).
        last_only = plain(op) or op.startswith(LAST_ONLY) or (op.startswith("imul") and "," in parts)
        if not parts or not last_only:
            regs.clear()  # it may write registers it does not name
            return
        if dest is None:
            return  # a store to memory, or a vector register
        m = re.match(r"-?0x[0-9a-f]+\(%rip\),(%\w+)\s+#\s*([0-9a-f]+)", raw)
        if op.startswith("lea") and m and FAMILY.get(m.group(1)) == dest:
            to = int(m.group(2), 16)
            if to in lib.functions:
                regs[dest] = {("ifunc", lib, to) if to in lib.ifuncs else ("fn", lib, to)}
                return
        # Zero: a null function pointer, which no call or jump runs.
        src_text = parts.rsplit(",", 1)[0].strip()
        if (op.startswith("xor") and FAMILY.get(src_text) == dest) or \
                (op.startswith("mov") and re.fullmatch(r"\$(0x0|0)", src_text)):
            regs[dest] = {NULL}
            return
        src = FAMILY.get(src_text)
        if op in ("mov", "movq") and src is not None and src in regs and last.startswith("%r"):
            regs[dest] = set(regs[src])
            return
        regs.pop(dest, None)

    @staticmethod
    def writes(ins, reg):
        """Whether an instruction may write reg other than by push, pop, call, ret."""
        at, op, args = ins
        args = operands(args)
        if op.startswith(("cmp", "test", "bt", "push", "call", "ret")) or op.startswith("j"):
            return False
        if op.startswith("xchg") and reg in args.split(","):
            return True
        return args == reg or args.endswith("," + reg)

    @staticmethod
    def rbp_restore(ins):
        """k for an instruction that sets %rsp to %rbp - k (leave: 0), or None."""
        at, op, args = ins
        args = operands(args)
        if op.startswith("leave") or (op.startswith("mov") and args == "%rbp,%rsp"):
            return 0
        m = re.match(r"(-0x[0-9a-f]+)\(%rbp\),%rsp$", args)
        if op.startswith("lea") and m:
            return -int(m.group(1), 0)
        return None

    @staticmethod
    def growth(lib, ins):
        """The bytes an instruction takes from the stack (0 if none, or if it frees)."""
        at, op, args = ins
        args = operands(args)
        if op.startswith("push"):
            return 8
        if op.startswith("pop") and args == "%rsp":
            raise Unknown(f"%rsp written by 'pop %rsp' at {lib.short}+{at:#x}")
        if op == "enter":
            raise Unknown(f"enter at {lib.short}+{at:#x}")
        if Walker.rbp_restore(ins) is not None:
            return 0  # checked against the frame pointer by the caller
        if not Walker.writes(ins, "%rsp"):
            return 0
        m = re.match(r"\$(0x[0-9a-f]+|-?\d+),%rsp$", args)
        if m and op.startswith(("sub", "add")):
            value = signed(int(m.group(1), 0))
            value = value if op.startswith("sub") else -value
            return max(value, 0)
        m = re.match(r"(-?0x[0-9a-f]+)?\(%rsp\),%rsp$", args)
        if m and op.startswith("lea"):
            return max(-int(m.group(1) or "0", 0), 0)
        raise Unknown(f"%rsp written by '{op} {args}' at {lib.short}+{at:#x}")


def default_libs():
    libs = []
    for name in DEFAULT_LIBS:
        path = run("gcc", f"-print-file-name={name}").strip()
        if path != name:
            libs.append(path)
    return libs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lib", action="append",
                    help="a shared library to read, in lookup order (default: the compiler's " +
                         ", ".join(DEFAULT_LIBS) + ")")
    ap.add_argument("--inserted", action="append",
                    help="a routine the compiler inserts, for the `inserted` line (default: " +
                         ", ".join(DEFAULT_INSERTED) + ")")
    ap.add_argument("names", nargs="*", help="exported functions to bound, by their symbol names "
                    "(default: operator new and delete, the std throw and assert helpers, malloc, free, "
                    "and the string routines)")
    a = ap.parse_args()
    libs = [Library(p) for p in (a.lib or default_libs())]
    walker = Walker(libs)
    print("# Computed by tools/stack_summary.py from:")
    for lib in libs:
        print(f"#   {lib.path}")
    unknown = 0
    for name in a.names or DEFAULT_NAMES:
        try:
            print(f"stack {name} {walker.bound_of(('import', name))}")
        except Unknown as e:
            unknown += 1
            print(f"stack_summary: {name}: unknown: {e}", file=sys.stderr)
    inserted = 0
    for name in a.inserted or DEFAULT_INSERTED:
        try:
            bound = walker.bound_of(("import", name))
            inserted = None if inserted is None else max(inserted, bound)
        except Unknown as e:
            print(f"stack_summary: inserted: unknown: {name}: {e}", file=sys.stderr)
            if inserted is not None:
                unknown += 1
            inserted = None
    if inserted is not None:
        print(f"inserted {inserted}")
    return 1 if unknown else 0


if __name__ == "__main__":
    sys.exit(main())
