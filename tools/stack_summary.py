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
the function's own `mov %rsp,%rbp` gave %rbp. An alignment of %rsp down
to 2^k (`and $-2^k,%rsp`) counts as 2^k - 1 more bytes. Paths that meet with
different offsets make the bound unknown; so does a ret with stack still
taken (a return to a pushed address). The paths start at the entry and
at every landing pad (the function's exception table, .gcc_except_table)
of a call the walk reaches: the unwinder enters the pad, when what the
call calls throws, with %rsp and the callee-saved registers as at that
call; this holds also for a call that cannot return. Code no path
reaches counts nothing. A call of a function that cannot return (no path from its entry
or its landing pads reaches a ret, or a jump out to one that can) does
not continue past the call. An exception table this reader cannot decode
makes the function unknown; so does a CIE with an augmentation it cannot
read fully, for its functions, or for every function of the library when
which function an entry covers cannot be read. A cycle of jumps, each taken with %rsp at its function's entry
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
treated as a jump inside it. Otherwise, when the index comes from two
registers masked by `and $m` (the nearest two masks above the jump, as in
glibc's SSE string compare: the difference of two alignments, with a
compare and a swap on one path), every pair of masked values, at most
256, is run from the masks to the jump through cmp, the conditional
jumps, xchg, mov, lea, sub and a load `movslq (%T,%I,4)` from a table of
offsets, at their operand width (64 or 32 bits); each path that reaches
the jump gives one target, which shall be an instruction of the function.
A branch is followed only on the flags of a modelled register compare;
only a short list of vector moves and compares may stand between (none
that writes a general register or the flags without naming it, such as
pcmpistri); any other instruction, or an 8- or 16-bit operand, makes the
jump unknown. The table is read only from a section with file contents
that is not writable and that no relocation writes. No other jump may
enter that code after the first mask, and the function may have no other
computed jump.

A function pointer passed as an argument is followed: the walk knows
which registers hold the address of a function (`lea f(%rip)`, a copy, a
join of paths) or zero, passes the argument registers into a call or
jump, and bounds `call *%R` or `jmp *%R` by every function R may hold (a
zero runs no code). It also knows small sets of integers (at most
MAX_VALUES): `and $m` gives 0..m whatever the register held, and shl,
add, lea and mov compute the new set in the width written (an 8- or
16-bit write keeps the upper bits, so it is not known). A `jmp *%R`
whose R holds such a set on every path to it jumps to each value, which
shall be an instruction of the function or a function (glibc's
`(index & 15) * 96` added to a table's address). A call forgets the
caller-saved registers; an instruction that may write a register it
does not name forgets them all.

A call or jump into a routine that only ends the program (glibc's abort
and fatal-error exits, also the dynamic loader's _dl_fatal_printf, and
libstdc++'s std::terminate and __cxa_call_terminate, whose call of the
terminate handler is not followed; and code from which every instruction reached can
reach a call or jump into one of them, with no ret, indirect jump, other
outward jump, call of a routine that may throw (its walk reaches the
unwinder, or is unknown) or end without one, such as glibc's message
routine and malloc's error printer; __cxa_throw, which calls the unwinder
and then std::terminate, is no such code) is
assumed not taken: it adds nothing, and the line's keyword becomes
`stack-nonfatal` or `inserted-nonfatal`, which pork reads as the same
bound with that assumption named in the verdict. --count-fatal-paths
walks those routines too. In operator new, the call of the new handler
(`call *%rax` right after `std::get_new_handler()`, a test and a branch)
is left out, and the keyword gets `-nohandler`: pork uses such a line only
when the analysed program never names std::set_new_handler.

A call through one of glibc's allocator hooks (__rtld_malloc,
__rtld_calloc, __rtld_realloc, __rtld_free: the dynamic loader's pointers
to the allocator, called on the slow path of __tls_get_addr) counts the
larger bound of the values rtld itself stores into it: the minimal
allocator of the loader, stored at start-up as an lea of one of its
functions, and libc's function of that name @GLIBC_2.2.5, which rtld
looks up by name once libc is loaded. A hook's slot is the one rtld
stores the result of looking up its name into; all the lookups call one
routine, which rtld also calls with "free", from a function that names
the one symbol version GLIBC_2.2.5 (libc's base version, which rtld
asks for); every
rip-relative write into it in the loader's code shall be one of those
two, read from the straight-line code before it, the slot's address
shall not be used otherwise (an lea, an immediate, a relocation that
writes it or holds its address) and it shall start as zero, or the line
is unknown. A store through a pointer to a neighbouring object plus a
displacement is not seen: the assumption covers it. The line's keyword
gets `-rtldmalloc`, which pork names as the assumption `rtld's allocator
hooks hold only what rtld stores into them by name: its minimal
allocator or libc's malloc, calloc, realloc and free`. Every other call through a pointer stays unknown.

Calls through glibc's __rtld_mutex_lock and __rtld_mutex_unlock (the
loader's mutex hooks, also called through a register loaded from the
slot) count the larger bound of the values rtld stores there: its no-op
stub, an lea of one of its functions, and libc's pthread_mutex_lock or
pthread_mutex_unlock, whose address rtld computes as the link map's
l_addr (or zero) plus the value of the symbol it looks up by name and
version, read by a walk of every path to the store. The slots are those
into which rtld stores such an address. Another store, the slot's
address taken anywhere in the loader (an lea, an immediate, a
relocation), or a slot that does not start as zero makes the line
unknown. A store through a pointer to a neighbouring object plus a
displacement is not seen (the loader has no object sizes to check it
against); that the hooks get no other writes is part of the assumption.
The keyword gets `-rtldmutex`, which pork names as the assumption
`rtld's mutex hooks hold only what rtld stores into them by name: its
no-op stub or libc's pthread_mutex_lock and pthread_mutex_unlock`.

The unwinder is not walked: a call of _Unwind_RaiseException,
_Unwind_Resume, _Unwind_Resume_or_Rethrow or _Unwind_ForcedUnwind counts
its return address (R), and the path goes on after it, except after
_Unwind_Resume, which does not return. A function whose walk reaches one
(also through a landing pad) gets a line `throws <name>` next to its
`stack` line: pork adds the unwinder's own use, the user's `unwind`
line, on top. An --inserted routine that reaches one makes the
`inserted` line unknown, since that line has no room for the unwinder.

A bound is unknown when the walk reaches an indirect call or jump other
than through the GOT, a register known to hold functions or such a
computed jump, a function it cannot find, recursion (but see --depth), an IFUNC resolver that calls or jumps out, a
write of %rsp other than push, pop, leave, constant adjustments and an
alignment to a power of two, a
push or decrease of %rsp that a backward jump can repeat (a loop), or
code that runs on past the end of its function. A trap (ud0, ud1, ud2,
hlt) ends its path: it faults, and a handler that returns runs it again. The
function is then left out of the file and the reason goes to stderr.

--depth ROUTINE N bounds the call cycles through ROUTINE: as many as N
activations of it at once, and a call that would make one more is
assumed not taken. The file gets the line `depth ROUTINE N`, and a line
whose bound relies on it gets `-depth`, which pork reads with the
assumption that the cycle through ROUTINE is at most N deep. A cycle that
does not pass through such a routine is still recursion.

The numbers belong to the libraries read, with their build: compute the
file again for another libc or libstdc++.
"""
import argparse
import bisect
import re
import struct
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
# The most values a register's known set may have.
MAX_VALUES = 4096
ARGUMENT_REGISTERS = ("%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9")
CALLEE_SAVED = ("%rbx", "%rbp", "%r12", "%r13", "%r14", "%r15")
CALLER_SAVED = ("%rax", "%rcx", "%rdx", "%rsi", "%rdi", "%r8", "%r9", "%r10", "%r11")
# Instructions that end their path: they fault in user mode (SIGILL,
# SIGSEGV) and a handler that returns runs them again. int3 is not one: a
# handler for its SIGTRAP returns after it.
TRAPS = re.compile(r"(ud[012][lqw]?|hlt)")
# Instructions that write no general register.
NO_REGISTER_WRITE = ("cmp", "cmpb", "cmpw", "cmpl", "cmpq", "test", "testb", "testw", "testl", "testq",
                     "bt", "btl", "btq", "nop", "nopw", "nopl", "endbr64", "endbr32", "ud2", "hlt",
                     "pause", "lfence", "mfence", "sfence")
DEFAULT_LIBS = ("libstdc++.so.6", "libc.so.6", "libgcc_s.so.1", "libm.so.6", "ld-linux-x86-64.so.2")
# The pthread mutex routines rtld looks up by name and stores into its
# mutex hooks (__rtld_mutex_lock, __rtld_mutex_unlock).
RTLD_MUTEX = ("pthread_mutex_lock", "pthread_mutex_unlock")
# Routines that only end the program: glibc's abort and fatal-error exits
# (_dl_fatal_printf: the dynamic loader's, which prints and calls _exit).
# rtld's allocator hooks, by the name it looks each one up with (-rtldmalloc).
RTLD_ALLOC = ("malloc", "calloc", "realloc", "free")
# std::terminate (_ZSt9terminatev) and __cxa_call_terminate call the
# terminate handler, which is not followed (std::set_terminate).
FATAL = ("abort", "__libc_fatal", "__fortify_fail", "__chk_fail", "__stack_chk_fail", "_dl_fatal_printf",
         "_ZSt9terminatev", "__cxa_call_terminate")
# The unwinder's entry points (libgcc_s): a call of one counts its return
# address, and the function gets a `throws` line; pork adds the unwinder's
# own use, the user's `unwind` line. _Unwind_Resume does not return.
UNWINDER = ("_Unwind_RaiseException", "_Unwind_Resume", "_Unwind_Resume_or_Rethrow", "_Unwind_ForcedUnwind")


def run(*cmd, check=True):
    return subprocess.run(cmd, check=check, capture_output=True, text=True).stdout


def plain(op):
    """op writes only its last operand and the flags (not a string, exchange or
    repeated instruction, which write registers they do not name)."""
    return op.startswith(PLAIN) and not op.startswith(("cmpxchg", "xadd")) and \
        not re.match(r"(movs|stos|lods|scas|cmps|ins|outs)[bwlq]?$", op)


def trap(op):
    """Whether the mnemonic is one of TRAPS (objdump may add a size suffix)."""
    return TRAPS.fullmatch(op) is not None


def operands(args):
    """The operands of an instruction, without objdump's `# address <symbol>` note."""
    return args.split("#", 1)[0].strip()


# Instructions the index computation of a table jump may pass without
# changing a general register or the flags: moves and compares of vector
# registers and loads into them (no pcmpistri/pcmpestri, which write %ecx
# or %xmm0, and no ptest, which writes the flags).
ANY_FLAGS_KEPT = ("nop", "nopl", "nopw", "movdqa", "movdqu", "movaps", "movups", "pxor", "por", "pand",
                  "pcmpeqb", "pcmpeqw", "pcmpeqd", "pcmpgtb", "pcmpgtw", "pcmpgtd", "pminub", "psubb",
                  "palignr", "pslldq", "psrldq")


def canon(name):
    """The 64-bit register a register name is part of, or None."""
    return next((k for k, v in ALIASES.items() if name in v), None)


def signed(value):
    return value - (1 << 64) if value >= 1 << 63 else value


class Unknown(Exception):
    pass


def uleb(data, i):
    value = shift = 0
    while True:
        b = data[i]
        i += 1
        value |= (b & 0x7f) << shift
        shift += 7
        if b < 0x80:
            return value, i


def sleb(data, i):
    value = shift = 0
    while True:
        b = data[i]
        i += 1
        value |= (b & 0x7f) << shift
        shift += 7
        if b < 0x80:
            return (value - (1 << shift) if b & 0x40 else value), i


def encoded(data, i, enc, here):
    """A DWARF exception-handling pointer at data[i] (address here), as
    (value, next i); absolute or pc-relative only."""
    if enc == 0xff:
        return None, i
    form, app = enc & 0x0f, enc & 0x70
    if enc & 0x80 or app not in (0x00, 0x10):
        raise ValueError(f"pointer encoding {enc:#x}")
    if form == 0x00 or form == 0x04:
        value, i = struct.unpack_from("<Q", data, i)[0], i + 8
    elif form == 0x0c:
        value, i = struct.unpack_from("<q", data, i)[0], i + 8
    elif form == 0x03:
        value, i = struct.unpack_from("<I", data, i)[0], i + 4
    elif form == 0x0b:
        value, i = struct.unpack_from("<i", data, i)[0], i + 4
    elif form == 0x02:
        value, i = struct.unpack_from("<H", data, i)[0], i + 2
    elif form == 0x0a:
        value, i = struct.unpack_from("<h", data, i)[0], i + 2
    elif form == 0x01:
        value, i = uleb(data, i)
    elif form == 0x09:
        value, i = sleb(data, i)
    else:
        raise ValueError(f"pointer encoding {enc:#x}")
    return (value + here if app == 0x10 else value) & ((1 << 64) - 1), i


def read_landing_pads(path):
    """Every unwind entry's call-site table: FDE start -> [(lo, hi, pad)],
    or None for an entry whose table cannot be decoded (x86-64 ELF,
    .eh_frame and .gcc_except_table)."""
    with open(path, "rb") as f:
        elf = f.read()
    shoff, = struct.unpack_from("<Q", elf, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", elf, 0x3a)
    sections = []
    for k in range(shnum):
        name, kind, flags, addr, offset, size = struct.unpack_from("<IIQQQQ", elf, shoff + k * shentsize)
        sections.append((name, kind, addr, offset, size))
    strtab = sections[shstrndx]
    names = {}
    for name, kind, addr, offset, size in sections:
        end = elf.index(b"\0", strtab[3] + name)
        names[elf[strtab[3] + name:end].decode()] = (addr, offset, size)
    if ".eh_frame" not in names:
        return {}

    def at(vaddr):
        """The file offset of vaddr, in a section that has it."""
        for addr, offset, size in names.values():
            if addr and addr <= vaddr < addr + size:
                return offset + vaddr - addr
        raise ValueError(f"no section has {vaddr:#x}")

    ehaddr, ehoff, ehsize = names[".eh_frame"]
    cies, out = {}, {}
    i = ehoff
    while i < ehoff + ehsize:
        length, = struct.unpack_from("<I", elf, i)
        if length == 0:
            break
        head = i + 4
        if length == 0xffffffff:
            length, = struct.unpack_from("<Q", elf, i + 4)
            head = i + 12
        end = head + length
        ident, = struct.unpack_from("<I", elf, head)
        here = lambda j: ehaddr + j - ehoff
        if ident == 0:  # a CIE: its augmentation and encodings
            j = head + 5
            aug_end = elf.index(b"\0", j)
            aug = elf[j:aug_end].decode()
            j = aug_end + 1
            if "eh" in aug:
                j += 8
            _, j = uleb(elf, j)
            _, j = sleb(elf, j)
            j = j + 1 if elf[head + 4] == 1 else uleb(elf, j)[1]
            fde_enc, lsda_enc = 0x00, 0xff
            # complete: every letter read, so the FDEs' LSDA pointers are
            # known; starts: the FDEs' start encoding is known (an R read,
            # or no letter could have one).
            complete, starts = aug in ("", "eh"), aug in ("", "eh")
            if aug.startswith("z"):
                _, j = uleb(elf, j)
                complete, seen_r = True, False
                for c in aug[1:]:
                    if c == "R":
                        fde_enc, j, seen_r = elf[j], j + 1, True
                    elif c == "L":
                        lsda_enc, j = elf[j], j + 1
                    elif c == "P":
                        enc = elf[j]
                        j += 1
                        try:
                            _, j = encoded(elf, j, enc & 0x7f, here(j))
                        except ValueError:
                            complete = False
                            break
                    elif c not in ("S", "B"):
                        complete = False
                        break
                # Past an unread letter an R may still come.
                starts = complete or seen_r
            cies[i] = (aug, fde_enc, lsda_enc, complete, starts)  # an FDE points at the length field
        else:
            cie = cies.get(head - ident)
            if cie is None or not cie[4]:
                # Which function this entry covers is not known.
                out[None] = "an unwind entry " + ("whose CIE was not read" if cie is None else
                                                  f"of a CIE with augmentation '{cie[0]}'") + " cannot be read"
                i = end
                continue
            aug, fde_enc, lsda_enc, complete, _ = cie
            j = head + 4
            start = None
            try:
                start, j = encoded(elf, j, fde_enc, here(j))
                if not complete:
                    out[start] = None
                    i = end
                    continue
                _, j = encoded(elf, j, fde_enc & 0x0f, here(j))
                lsda = None
                if aug.startswith("z"):
                    _, j = uleb(elf, j)
                    if "L" in aug:
                        lsda, j = encoded(elf, j, lsda_enc, here(j))
                if lsda:
                    out[start] = call_sites(elf, at(lsda), start, at)
            except (ValueError, IndexError, struct.error):
                if start is None:
                    out[None] = "an unwind entry's start cannot be read"
                else:
                    out[start] = None
        i = end
    return out


def call_sites(elf, k, start, at):
    """The call-site table of the LSDA at file offset k for the function at
    start: [(lo, hi, pad)] for the entries with a landing pad."""
    lpstart_enc, k = elf[k], k + 1
    lpstart, k = encoded(elf, k, lpstart_enc, 0)
    lpstart = start if lpstart is None else lpstart
    ttype_enc, k = elf[k], k + 1
    if ttype_enc != 0xff:
        _, k = uleb(elf, k)
    cs_enc, k = elf[k], k + 1
    if cs_enc & 0x70:
        raise ValueError(f"call-site encoding {cs_enc:#x}")
    length, k = uleb(elf, k)
    table, stop = [], k + length
    while k < stop:
        lo, k = encoded(elf, k, cs_enc, 0)
        size, k = encoded(elf, k, cs_enc, 0)
        pad, k = encoded(elf, k, cs_enc, 0)
        _, k = uleb(elf, k)
        if pad:
            table.append((start + lo, start + lo + size, lpstart + pad))
    return table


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

    def landing_pads(self, start):
        """The call-site table of the function whose unwind entry starts at
        start: [(lo, hi, pad)], a call whose return address - 1 is in
        [lo, hi) lands at pad when what it calls throws. Raises Unknown when
        the entry has an exception table this reader cannot decode."""
        if not hasattr(self, "pads"):
            self.pads = read_landing_pads(self.path)
        if None in self.pads:
            raise Unknown(f"{self.short}: {self.pads[None]}")
        found = self.pads.get(start, [])
        if found is None:
            raise Unknown(f"{self.name(start)}: its exception table cannot be read")
        return found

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
        self.code[addr] = instructions(out)
        return self.code[addr]

    def all_code(self):
        """Every instruction of the library's code."""
        if not hasattr(self, "whole"):
            self.whole = instructions(run("objdump", "-d", "--no-show-raw-insn", "-M", "att", "--wide", self.path))
        return self.whole

    def section_bytes(self, vaddr):
        """(the file's bytes, the offset of vaddr, the end of its section) for
        a section with file contents that holds vaddr; None in a NOBITS
        section (zero at start), or ValueError when no section holds it."""
        with open(self.path, "rb") as f:
            elf = f.read()
        shoff, = struct.unpack_from("<Q", elf, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", elf, 0x3a)
        for k in range(shnum):
            _, kind, _, addr, offset, size = struct.unpack_from("<IIQQQQ", elf, shoff + k * shentsize)
            if addr and addr <= vaddr < addr + size:
                return None if kind == 8 else (elf, offset + vaddr - addr, offset + size)
        raise ValueError(f"no section has {vaddr:#x}")

    def read_only(self, vaddr, n):
        """The n bytes at vaddr, from a section with file contents that is
        not writable, with no relocation that writes any of them; else
        Unknown."""
        with open(self.path, "rb") as f:
            elf = f.read()
        shoff, = struct.unpack_from("<Q", elf, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", elf, 0x3a)
        for k in range(shnum):
            _, kind, flags, addr, offset, size = struct.unpack_from("<IIQQQQ", elf, shoff + k * shentsize)
            if addr and addr <= vaddr and vaddr + n <= addr + size:
                if kind != 1 or flags & 1:  # PROGBITS, not SHF_WRITE
                    raise Unknown(f"{self.short}: the table entry at {vaddr:#x} is in a writable section or "
                                  "one without file contents")
                if not hasattr(self, "relocated"):
                    self.relocated = set()
                    for line in run("readelf", "-W", "-r", self.path).splitlines():
                        f = line.split()
                        if len(f) >= 3 and re.fullmatch(r"[0-9a-f]{8,16}", f[0]):
                            self.relocated.add(int(f[0], 16))
                if any(vaddr - 7 <= r < vaddr + n for r in self.relocated):
                    raise Unknown(f"{self.short}: a relocation writes the table entry at {vaddr:#x}")
                return elf[offset + vaddr - addr:offset + vaddr - addr + n]
        raise Unknown(f"{self.short}: no section holds the table entry at {vaddr:#x}")

    def cstring(self, vaddr):
        """The NUL-terminated string at vaddr in a section with file contents, or None."""
        try:
            found = self.section_bytes(vaddr)
        except ValueError:
            return None
        if found is None:
            return None
        elf, at, stop = found
        end = elf.find(b"\0", at, stop)
        return None if end < 0 else elf[at:end].decode("latin-1")


def instructions(out):
    """objdump's lines as (address, mnemonic, operands), prefixes dropped."""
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
    return ins


class Walker:
    def __init__(self, libs, fatal=True):
        self.libs = libs
        self.memo = {}
        self.fatal = fatal
        self.fatal_memo = {}
        # What the walk left out, as the line's keyword says: "nonfatal" (a
        # call into the fatal-error path), "nohandler" (operator new's call
        # of the new handler).
        self.skipped = set()
        self.skips = {}  # memo key -> what its walk left out
        # Call cycles the user bounds: (path, address) of a routine -> its
        # most activations at once (--depth).
        self.depths = {}
        self.stack = []  # (key, entered by a jump) of the functions being walked
        self.open_heads = set()  # heads of jump cycles that are still being walked
        self.returning = {}  # (path, addr, entry) -> whether it can return
        # Routines whose fatal-error decision is in progress, and whether a
        # walk for may_throw is running (in it, they end the path).
        self.deciding = set()
        self.in_may_throw = False
        # The decisions in progress an answer leaned on: such results are not
        # memoized until those decisions are made.
        self.tainted = set()
        self.throw_memo = {}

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
            if slot is None and "__tls_get_addr" in lib.exports:
                hook = self.rtld_alloc(lib).get(int(m.group(1), 16))
                if hook is not None:
                    return ("rtldmalloc", lib, hook)
                mutex = self.rtld_mutex(lib).get(int(m.group(1), 16))
                if mutex is not None:
                    return ("rtldmutex", lib, mutex)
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
        if where[0] == "rtldmalloc":
            # The values rtld stores into an allocator hook (-rtldmalloc).
            self.skipped.add("rtldmalloc")
            return max(self.bound_of(c, jump, args) for c in where[2])
        if where[0] == "rtldmutex":
            # The values rtld stores into its mutex hooks (-rtldmutex).
            self.skipped.add("rtldmutex")
            return max(self.bound_of(c, jump, args) for c in where[2])
        if where[0] == "import":
            lib, addr = self.export(where[1])
            return self.bound_of(("ifunc", lib, addr) if addr in lib.ifuncs else ("fn", lib, addr), jump, args)
        if where[0] == "ifunc":
            return max(self.bound_of(c, jump, args) for c in self.candidates(where[1], where[2]))
        return self.bound(where[1], where[2], jump, args, where[3] if len(where) > 3 else None)

    def resolve(self, where):
        """An import as ("fn" | "ifunc", lib, addr)."""
        if where[0] == "import":
            lib, addr = self.export(where[1])
            return ("ifunc", lib, addr) if addr in lib.ifuncs else ("fn", lib, addr)
        return where

    # The fatal-error path (assumption, unless --count-fatal-paths): a call or
    # jump into a routine that only ends the program is not taken. Those
    # routines are the FATAL exports, the one routine such an export calls
    # when it has no return (glibc's message routine), and any function
    # without a return, an indirect call or jump, whose every call and
    # outward jump goes into one of them (malloc's error printer).
    def unwinder(self, where):
        """The name of the unwinder entry point where is, or None."""
        if where[0] == "import":
            try:
                where = self.resolve(where)
            except Unknown:
                return None
        if where[0] != "fn":
            return None
        lib, addr = where[1], where[2]
        if len(where) > 3:
            return None
        return next((n for n in UNWINDER if lib.exports.get(n) == addr), None)

    def rtld_alloc(self, lib):
        """glibc's allocator hooks in the dynamic loader lib (__rtld_malloc,
        __rtld_calloc, __rtld_realloc, __rtld_free): {slot: the values rtld
        stores there}; empty when lib has none. A hook's slot is the one rtld
        stores the result of looking up its name ("malloc", ...) into. Every
        store into it (a rip-relative write in lib's code) shall be an lea
        of a function of lib (the minimal allocator of start-up) or that
        lookup's result (libc's function of that name @GLIBC_2.2.5);
        otherwise Unknown."""
        if not hasattr(lib, "rtld_alloc"):
            try:
                lib.rtld_alloc = self.read_rtld_alloc(lib)
            except Unknown as e:
                lib.rtld_alloc = e
        if isinstance(lib.rtld_alloc, Unknown):
            raise lib.rtld_alloc
        return lib.rtld_alloc

    def read_rtld_alloc(self, lib):
        code = lib.all_code()
        targets = lib.branch_targets()
        stores = {}
        for i, (at, op, args) in enumerate(code):
            # A write: the rip-relative operand is the last one (also the
            # only one), or any operand of an exchange.
            m = re.match(r"(?:.*,)?-?0x[0-9a-f]+\(%rip\)\s+#\s*([0-9a-f]+)", args)
            x = re.search(r"\(%rip\)[^#]*#\s*([0-9a-f]+)", args)
            if op.startswith(("xchg", "xadd", "cmpxchg")) and x:
                stores.setdefault(int(x.group(1), 16), []).append(i)
            elif m and not op.startswith(("cmp", "test", "bt", "push", "call", "j", "nop", "prefetch")):
                stores.setdefault(int(m.group(1), 16), []).append(i)
        values = {slot: [self.stored(lib, code, targets, i) for i in idx] for slot, idx in stores.items()}
        looked_up = lambda v, name: v is not None and v[0] == "lookup" and v[1] == name
        hooks = {}  # name -> slot
        for name in RTLD_ALLOC:
            slots = [s for s, vs in values.items() if any(looked_up(v, name) for v in vs)]
            if len(slots) > 1:
                raise Unknown(f"{lib.short}: rtld stores the {name} it looks up into more than one place")
            if slots:
                hooks[name] = slots[0]
        if "malloc" not in hooks:
            return {}
        # The lookup by name: one routine for every hook, which rtld also
        # calls for free.
        callees = {v[2] for name, slot in hooks.items() for v in values[slot] if looked_up(v, name)}
        if len(callees) != 1 or "free" not in hooks:
            raise Unknown(f"{lib.short}: the calls that give rtld's allocator hooks libc's functions are not "
                          "one routine that also looks up free")
        for name, slot in hooks.items():
            for i, v in zip(stores[slot], values[slot]):
                if looked_up(v, name):
                    self.base_version(lib, code, code[i][0], name)
        out = {}
        for name, slot in hooks.items():
            self.slot_alone(lib, slot, f"__rtld_{name}")
            found = []
            for i, v in zip(stores[slot], values[slot]):
                if looked_up(v, name):
                    found.append(("import", f"{name}@GLIBC_2.2.5"))
                elif v is not None and v[0] == "fn":
                    found.append(("fn", lib, v[1]))
                else:
                    raise Unknown(f"the store into __rtld_{name} at {lib.short}+{code[i][0]:#x} is neither a "
                                  f"function of {lib.short} nor the {name} it looks up")
            out[slot] = tuple(dict.fromkeys(found))
        return out

    def rtld_mutex(self, lib):
        """glibc's __rtld_mutex_lock and __rtld_mutex_unlock in the dynamic
        loader lib: {slot: the values rtld stores there}, for the slots rtld
        stores the address of a pthread_mutex_lock or pthread_mutex_unlock
        it looks up by name into. Every store into such a slot (a
        rip-relative write in lib's code) shall be an lea of a function of
        lib (the no-op stub of start-up) or such an address, read by
        rtld_values; nothing else in lib may take the slot's address (an
        lea, an immediate, a relocation), and its initial value shall be
        zero. Otherwise Unknown."""
        if not hasattr(lib, "rtld_mutex"):
            try:
                lib.rtld_mutex = self.read_rtld_mutex(lib)
            except Unknown as e:
                lib.rtld_mutex = e
        if isinstance(lib.rtld_mutex, Unknown):
            raise lib.rtld_mutex
        return lib.rtld_mutex

    def read_rtld_mutex(self, lib):
        code = lib.all_code()
        stores = {}
        for i, (at, op, args) in enumerate(code):
            m = re.fullmatch(r"(%\w+),-?0x[0-9a-f]+\(%rip\)\s+#\s*([0-9a-f]+)\s*(?:<.*>)?", args.strip())
            if op in ("mov", "movq") and m:
                stores.setdefault(int(m.group(2), 16), []).append(i)
        found = {}
        for slot, idx in stores.items():
            values = [self.rtld_values(lib, code[i][0], code[i][2].split(",")[0].strip()) for i in idx]
            if not any(v is not None and any(t[0] == "addr" and t[1] in RTLD_MUTEX for t in v) for v in values):
                continue
            out = []
            for i, v in zip(idx, values):
                for t in v or [None]:
                    if t is not None and t[0] == "fn":
                        out.append(("fn", lib, t[1]))
                    elif t is not None and t[0] == "addr" and t[1] in RTLD_MUTEX and t[2] is not None:
                        out.append(("import", f"{t[1]}@{t[2]}"))
                    else:
                        raise Unknown(f"the store into rtld's mutex hook at {lib.short}+{code[i][0]:#x} is "
                                      f"neither a function of {lib.short} nor a pthread mutex routine it looks up")
            self.slot_untouched(lib, code, slot, idx)
            found[slot] = tuple(dict.fromkeys(out))
        return found

    @classmethod
    def slot_untouched(cls, lib, code, slot, store_idx):
        """Unknown unless the only writes of slot are the stores at
        store_idx: every other rip-relative use of it is a load into a
        register, a call or jump through it or a compare, and slot_alone
        holds (no lea, immediate or relocation of its address, zero at
        start)."""
        rip = re.compile(r"\(%rip\)[^#]*#\s*([0-9a-f]+)")
        for i, (at, op, args) in enumerate(code):
            hit = rip.search(args)
            if i in store_idx or not hit or int(hit.group(1), 16) != slot:
                continue
            if op in ("mov", "movq") and re.fullmatch(r"-?0x[0-9a-f]+\(%rip\),%\w+", operands(args)):
                continue  # a load
            if op.startswith(("call", "jmp")) and operands(args).startswith("*"):
                continue  # a call or jump through it
            if op.startswith(("cmp", "test")):
                continue
            raise Unknown(f"rtld's mutex hook at {slot:#x} is used by '{op} {operands(args)}' at "
                          f"{lib.short}+{at:#x}")
        cls.slot_alone(lib, slot, f"rtld's mutex hook at {slot:#x}")

    def rtld_values(self, lib, at, reg):
        """The values reg may hold at the instruction at, by a forward walk
        of the function that holds it from its start (every path, joined):
        ("fn", address) for an lea of a function of lib, ("addr", name,
        version) for `base + st_value` of the symbol a direct call returns
        when made with the string name in %rsi and the string version in
        %rcx (base: 0, or a load from offset 0 of a register: the link
        map's l_addr). None when reg may hold anything else."""
        start = at if at in lib.functions else lib.containing(at)
        if start is None:
            return None
        code = lib.disassemble(start)
        index = {ins[0]: k for k, ins in enumerate(code)}
        if at not in index:
            return None
        # Entered only at its start: no jump from elsewhere into its body.
        inner = {int(t.group(1), 16) for t in (re.match(r"([0-9a-f]+) <", ins[2].strip()) for ins in code
                                                if ins[1].startswith("j")) if t}
        if any(start < t < start + lib.size_at[start] and t not in inner for t in lib.branch_targets()):
            return None
        TOP = None
        states = {0: {}}
        work = [0]

        def join(k, regs):
            if k >= len(code):
                return
            if k not in states:
                states[k] = dict(regs)
                work.append(k)
                return
            old = states[k]
            new = {r: old[r] | regs[r] for r in old if r in regs and old[r] is not TOP and regs[r] is not TOP}
            if new != old:
                states[k] = new
                work.append(k)

        seen = 0
        while work:
            seen += 1
            if seen > 20000:
                return None
            k = work.pop()
            regs = dict(states[k])
            a, op, raw = code[k]
            args = operands(raw)
            if a == at:
                continue  # the store itself: its value is read below
            if op.startswith(("ret", "iret", "sysret")) or trap(op):
                continue
            if op.startswith("j"):
                tm = re.match(r"([0-9a-f]+) <", raw.strip())
                if tm and int(tm.group(1), 16) in index:
                    join(index[int(tm.group(1), 16)], regs)
                if op not in ("jmp", "jmpq"):
                    join(k + 1, regs)
                continue
            if op.startswith("call"):
                name, version = regs.get("%rsi"), regs.get("%rcx")
                direct = re.fullmatch(r"[0-9a-f]+ <[^>]*>", raw.strip())
                for r in CALLER_SAVED:
                    regs.pop(r, None)
                if direct and name and len(name) == 1 and next(iter(name))[0] == "str":
                    ver = next(iter(version))[1] if version and len(version) == 1 and \
                        next(iter(version))[0] == "str" else None
                    regs["%rax"] = frozenset({("sym", next(iter(name))[1], ver)})
                join(k + 1, regs)
                continue
            parts = [x.strip() for x in args.split(",")] if args else []
            dest = FAMILY.get(parts[-1]) if parts else None
            m = re.fullmatch(r"-?0x[0-9a-f]+\(%rip\),(%\w+)\s+#\s*([0-9a-f]+)\s*(?:<.*>)?", raw.strip())
            if op.startswith("lea") and m and FAMILY.get(m.group(1)) == m.group(1):
                to = int(m.group(2), 16)
                text = None if to in lib.functions else lib.cstring(to)
                regs[m.group(1)] = frozenset({("fn", to)} if to in lib.functions else
                                             ({("str", text)} if text else set())) or TOP
                if not regs[m.group(1)]:
                    regs.pop(m.group(1))
            elif op in ("mov", "movq") and len(parts) == 2 and FAMILY.get(parts[0]) == parts[0] and \
                    dest == parts[1]:
                if parts[0] in regs:
                    regs[dest] = regs[parts[0]]
                else:
                    regs.pop(dest, None)
            elif op.startswith("xor") and len(parts) == 2 and parts[0] == parts[1] and dest is not None:
                regs[dest] = frozenset({("zero",)})
            elif op in ("mov", "movq") and len(parts) == 2 and re.fullmatch(r"\(%\w+\)", parts[0]) and \
                    dest == parts[1]:
                regs[dest] = frozenset({("base",)})  # l_addr, at offset 0 of the link map
            elif op in ("add", "addq") and len(parts) == 2 and dest == parts[1] and \
                    re.fullmatch(r"0x8\((%\w+)\)", parts[0]):
                sym = regs.get(FAMILY.get(parts[0][4:-1]))
                base = regs.get(dest)
                if sym and base and all(t[0] == "sym" for t in sym) and \
                        all(t[0] in ("base", "zero") for t in base):
                    regs[dest] = frozenset({("addr", t[1], t[2]) for t in sym})  # base + st_value
                else:
                    regs.pop(dest, None)
            elif op in NO_REGISTER_WRITE or op.startswith(("cmp", "test", "push", "nop", "endbr")):
                pass
            elif op.startswith("pop") and dest is not None:
                regs.pop(dest, None)
            elif (plain(op) or op.startswith(LAST_ONLY)) and parts:
                if dest is not None:
                    regs.pop(dest, None)
                # else: a write to memory
            else:
                regs = {}  # it may write registers it does not name
            join(k + 1, regs)
        state = states.get(index[at])
        if state is None:
            return None
        value = state.get(FAMILY.get(reg))
        return set(value) if value and FAMILY.get(reg) == reg else None

    @staticmethod
    def base_version(lib, code, at, name):
        """Unknown unless the function of lib that stores the looked-up
        name at at names one symbol version, GLIBC_2.2.5 (libc's base
        version on x86-64, which rtld asks for: glibc's GLIBC_2_0), by an
        lea of the string."""
        start = max((f for f in lib.functions if f <= at), default=None)
        end = min((f for f in lib.functions if f > at), default=None)
        if start is None:
            raise Unknown(f"the store of {name} at {lib.short}+{at:#x} is in no function")
        named = set()
        for a, op, args in code:
            if start <= a and (end is None or a < end) and op.startswith("lea"):
                m = re.search(r"\(%rip\)[^#]*#\s*([0-9a-f]+)", args)
                s = lib.cstring(int(m.group(1), 16)) if m else None
                if s is not None and s.startswith("GLIBC_"):
                    named.add(s)
        if named != {"GLIBC_2.2.5"}:
            raise Unknown(f"the function that looks up {name} in {lib.short} names the symbol versions "
                          f"{sorted(named)}, not GLIBC_2.2.5 alone")

    @staticmethod
    def slot_alone(lib, slot, what="__rtld_malloc"):
        """Unknown unless the slot's own address is used only by the
        rip-relative instructions that read, call or write it: no lea of
        it, no immediate equal to it, no relocation that writes it or
        holds its address, and it starts as zero. (A pointer to a
        neighbouring object plus a displacement is not seen: the
        assumption names that only rtld's stores write the slot.)"""
        for at, op, args in lib.all_code():
            m = re.search(r"\(%rip\)[^#]*#\s*([0-9a-f]+)", args)
            if op.startswith("lea") and m and int(m.group(1), 16) == slot:
                raise Unknown(f"the address of {what} is taken at {lib.short}+{at:#x}")
            if any(int(x, 16) == slot for x in re.findall(r"\$(0x[0-9a-f]+)", args)):
                raise Unknown(f"the address of {what} is an immediate at {lib.short}+{at:#x}")
        for line in run("readelf", "-W", "-r", lib.path).splitlines():
            f = line.split()
            if len(f) < 3 or not re.fullmatch(r"[0-9a-f]+", f[0]):
                continue
            # The address it holds: a RELATIVE one's addend (the last
            # field, without a symbol), or a symbol's value plus addend.
            addend = re.search(r"([+-]) ([0-9a-f]+)$", line)
            if "RELATIVE" in f[2] and re.fullmatch(r"[0-9a-f]+", f[-1]):
                value = int(f[-1], 16)
            elif addend and len(f) >= 5 and re.fullmatch(r"[0-9a-f]+", f[3]):
                value = int(f[3], 16) + int(addend.group(2), 16) * (1 if addend.group(1) == "+" else -1)
            else:
                value = None
            if int(f[0], 16) == slot or value == slot:
                raise Unknown(f"a relocation {'writes' if int(f[0], 16) == slot else 'holds the address of'} "
                              f"{what} in {lib.short}")
        found = lib.section_bytes(slot)
        if found is not None and any(found[0][found[1]:found[1] + 8]):
            raise Unknown(f"{what} does not start as zero in {lib.short}")

    @staticmethod
    def stored(lib, code, targets, i):
        """The value the store code[i] writes, from the straight-line code
        before it (back to a jump target, a jump, a ret or a function's
        start): ("fn", address) for an lea of a function of lib,
        ("lookup", name, callee) for the result of a direct call of callee
        made with an lea of the string name in %rsi, or None."""
        src = code[i][2].split(",")[0].strip()
        if FAMILY.get(src) != src:
            return None  # not a whole 64-bit register
        s = i
        while s > 0 and code[s][0] not in targets and code[s][0] not in lib.functions and \
                not code[s - 1][1].startswith(("j", "ret", "call*")) and not code[s - 1][2].startswith("*"):
            s -= 1
        regs = {}
        for at, op, args in code[s:i]:
            ops = operands(args)
            dest = FAMILY.get(ops.split(",")[-1].strip())
            m = re.match(r"-?0x[0-9a-f]+\(%rip\),(%\w+)\s+#\s*([0-9a-f]+)", args)
            if op.startswith("lea") and m and FAMILY.get(m.group(1)) == m.group(1):
                to = int(m.group(2), 16)
                name = None if to in lib.functions else lib.cstring(to)
                regs[m.group(1)] = ("fn", to) if to in lib.functions else (("str", name) if name else None)
            elif op in ("mov", "movq") and re.fullmatch(r"%\w+,%\w+", ops) and \
                    all(FAMILY.get(r) == r for r in ops.split(",")):
                a, b = ops.split(",")
                regs[b] = regs.get(a)
            elif op.startswith("call") and re.fullmatch(r"[0-9a-f]+ <[^>]*>", args):
                name = regs.get("%rsi")
                for r in CALLER_SAVED:
                    regs.pop(r, None)
                if name is not None and name[0] == "str":
                    regs["%rax"] = ("lookup", name[1], int(args.split()[0], 16))
            elif op.startswith(("cmp", "test", "nop", "endbr", "push")):
                pass
            elif plain(op) and dest is not None:
                regs.pop(dest, None)
            elif plain(op) and not ops.split(",")[-1].strip().startswith("%"):
                pass  # writes memory only
            else:
                regs = {}
        return regs.get(src)

    def is_fatal(self, where):
        return self.fatal and self.ends_program(where)

    def ends_program(self, where):
        """Whether where is one of those routines (a fact, whatever the
        assumption: none of them returns)."""
        where = self.resolve(where)
        if where[0] != "fn":
            return False
        entry = where[3] if len(where) > 3 else where[2]
        key = (where[1].path, where[2], entry)
        if key in self.deciding and self.in_may_throw:
            self.tainted.add(key)
            return True
        if key not in self.fatal_memo:
            self.fatal_memo[key] = False  # while it is being decided
            self.deciding.add(key)
            outer, self.tainted = self.tainted, set()
            try:
                answer = self.decide_fatal(where[1], where[2], entry)
            finally:
                self.deciding.discard(key)
                # Leaning on its own decision is settled by the answer.
                tainted = self.tainted - {key}
                self.tainted = outer | tainted
            if tainted:
                del self.fatal_memo[key]
                return answer
            self.fatal_memo[key] = answer
        return self.fatal_memo[key]

    def decide_fatal(self, lib, addr, entry):
        """A FATAL export, or code in which a call or jump into one of those
        routines can be reached from every instruction reached from entry:
        no ret, no indirect jump, no outward jump to anything else, no
        running on past the end, and no loop without a way to such a call
        (a loop that only spins is no fatal-error path). A call to anything
        else continues the path after it (a call of a routine being decided
        counts as returning). A trap or a call that cannot return for
        another reason (exit) does not make the code fatal."""
        try:
            if entry == addr and any(lib.exports.get(n) == addr for n in FATAL):
                return True
            code = lib.disassemble(addr)
            start, end = addr, addr + lib.size_at[addr]
            index = {ins[0]: k for k, ins in enumerate(code)}
            succ, ends, work, callees = {}, set(), [index[entry]], []
            while work:
                k = work.pop()
                if k >= len(code):
                    return False  # runs on past its end
                if k in succ:
                    continue
                at, op, args = code[k]
                nxt = []
                if op.startswith(("ret", "iret", "sysret")):
                    return False
                if not op.startswith(("call", "j")):
                    nxt.append(k + 1)
                else:
                    where = self.target(lib, code[k], start, end)  # Unknown for an indirect one
                    if where is None:
                        nxt.append(index[int(args.split()[0], 16)])
                    elif self.ends_program(where):
                        ends.add(k)  # this path ends in the fatal-error path
                    elif op.startswith("call"):
                        callees.append(where)
                        nxt.append(k + 1)
                    else:
                        return False  # a jump out to code that may return
                    if op.startswith("j") and op not in ("jmp", "jmpq"):
                        nxt.append(k + 1)
                succ[k] = nxt
                work.extend(nxt)
            # Every instruction reached shall reach a fatal end.
            pred = {}
            for k, ns in succ.items():
                for n in ns:
                    pred.setdefault(n, []).append(k)
            live, work = set(ends), list(ends)
            while work:
                for p in pred.get(work.pop(), []):
                    if p not in live:
                        live.add(p)
                        work.append(p)
            if live != set(succ):
                return False
            # A call of a routine that may throw leaves by the unwinder, not
            # into the fatal-error path (asked last: it walks the callee).
            return not any(self.may_throw(w) for w in callees)
        except (Unknown, KeyError, ValueError):
            return False

    def may_throw(self, where):
        """Whether the routine where may leave by the unwinder: it is an
        unwinder entry, or its walk reaches one (a `throws` line); a walk
        that is unknown counts as may throw. In that walk the routines
        whose decision is in progress end the path (a throw through them is
        found by their own decision, which looks at each of their calls);
        results that lean on that are not memoized (self.tainted)."""
        if self.unwinder(where):
            return True
        try:
            root = self.resolve(where)
        except Unknown:
            return True
        if root[0] == "fn" and (root[1].path, root[2], root[3] if len(root) > 3 else root[2]) in self.deciding:
            return False
        key = (root[0], root[1].path, root[2], frozenset(self.deciding))
        if key in self.throw_memo:
            return self.throw_memo[key]
        saved = (self.stack, self.open_heads, self.skipped, self.in_may_throw)
        self.stack, self.open_heads, self.skipped, self.in_may_throw = [], set(), set(), True
        try:
            self.bound_of(root)
            found = "throws" in self.skipped
        except Unknown:
            found = True
        finally:
            self.stack, self.open_heads, self.skipped, self.in_may_throw = saved
        self.throw_memo[key] = found
        return found

    def new_handler_call(self, lib, code, i):
        """operator new's call of the new handler: `call *%rax` right after
        `call std::get_new_handler()`, `test %rax,%rax` and a conditional jump."""
        if code[i][2] != "*%rax" or i < 3:
            return False
        get, test, branch = code[i - 3], code[i - 2], code[i - 1]
        if not get[1].startswith("call") or operands(test[2]) != "%rax,%rax" or not test[1].startswith("test") \
                or not branch[1].startswith("j") or branch[1].startswith("jmp"):
            return False
        try:
            where = self.target(lib, get, 0, 0)
        except Unknown:
            return False
        name = where[1] if where[0] == "import" else lib.name(where[2])
        return name.split("@")[0] == "_ZSt15get_new_handlerv"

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

    def enumerated_targets(self, lib, code, i, start, end):
        """The targets of `jmp *%R` at code[i] whose index comes from two
        registers masked by `and $m` (glibc's SSE string compare: the
        difference of two alignments, one swap on one path): every pair of
        masked values, at most 256, is run from the masks to the jump
        through cmp, the conditional jumps, xchg, mov, lea, sub and a load
        `movslq (%T,%I,4),%D` from the table, each path to the jump giving
        one target. Unknown unless the two masks are the nearest above the
        jump, no other jump enters the code after the first, every path
        that reaches the jump gives a known target, and every target is an
        instruction of this function."""
        at, op, args = code[i]
        jm = re.match(r"\*(%\w+)$", args.replace("notrack ", "").strip())
        if not jm or canon(jm.group(1)) is None:
            raise Unknown(f"indirect {op} at {lib.short}+{at:#x}")
        index = {ins[0]: k for k, ins in enumerate(code)}
        # The two masks nearest above the jump.
        masks, k = [], i - 1
        while k >= 0 and len(masks) < 2 and i - k <= 64:
            mm = re.match(r"\$(0x[0-9a-f]+|\d+),(%\w+)$", operands(code[k][2]))
            if code[k][1] in ("and", "andl", "andq") and mm and canon(mm.group(2)) is not None and \
                    not mm.group(2).endswith(("w", "b", "l", "h")) and \
                    canon(mm.group(2)) not in [r for r, _, _ in masks]:
                masks.append((canon(mm.group(2)), int(mm.group(1), 0), k))
            k -= 1
        if len(masks) < 2:
            raise Unknown(f"the index of the jump at {lib.short}+{at:#x} has no two masks above it")
        (ra, ma, ka), (rb, mb, kb) = masks
        first, second = min(ka, kb), max(ka, kb)
        if (ma + 1) * (mb + 1) > 256:
            raise Unknown(f"the masks above the jump at {lib.short}+{at:#x} give more than 256 pairs")
        for k in range(first + 1, second):
            if canon(self.written(code[k]) or "") in (ra, rb) or not (plain(code[k][1]) or
                                                                       code[k][1].startswith(("cmp", "test"))):
                raise Unknown(f"a masked register may change between the masks above {lib.short}+{at:#x}")
        # No jump from elsewhere enters the code after the first mask.
        low, high = code[first][0], at
        for ins in code:
            if ins[1].startswith("j") and not ins[2].startswith("*"):
                to = int(ins[2].split()[0], 16)
                if low < to <= high and not (low <= ins[0] <= high):
                    raise Unknown(f"the jump at {lib.short}+{ins[0]:#x} enters the index computation of the "
                                  f"jump at {lib.short}+{at:#x}")
            elif ins[1].startswith("j") and ins[0] != at:
                raise Unknown(f"another computed jump in the function, at {lib.short}+{ins[0]:#x}")
        if any(low < to <= high for to in lib.branch_targets() if not any(
                ins[1].startswith("j") and not ins[2].startswith("*") and int(ins[2].split()[0], 16) == to
                for ins in code)):
            raise Unknown(f"a jump from outside the function enters the index computation of "
                          f"{lib.short}+{at:#x}")
        targets = set()
        for a in range(ma + 1):
            for b in range(mb + 1):
                target = self.run_pair(lib, code, index, i, second + 1, {ra: a, rb: b}, low, high, jm.group(1))
                if target is not None:
                    targets.add(target)
        starts = {c[0] for c in code}
        for t in sorted(targets):
            if not (start <= t < end) or t not in starts:
                raise Unknown(f"the jump at {lib.short}+{at:#x} can reach {t:#x}, which is no instruction "
                              "of the function")
        return sorted(targets)

    def run_pair(self, lib, code, index, i, k, regs, low, high, jump_reg):
        """Runs code[k:] with the known register values regs to the jump at
        code[i]: its target, or None when the path leaves the code from low
        to high first. Only the instructions below are run, at their
        operand width (64 or 32 bits, a 32-bit write clearing the upper
        half); any other instruction, an operand of 8 or 16 bits, a flag
        test whose flags were not set by a modelled compare, or a register
        not known where it is needed makes it unknown."""
        at = code[i][0]
        flags, steps = None, 0  # flags: (ZF, CF) of the last modelled cmp

        def width(name):
            if re.fullmatch(r"%r(?:[abcd]x|si|di|bp|sp|\d+)", name):
                return 64
            if re.fullmatch(r"%(?:e(?:[abcd]x|si|di|bp|sp)|r\d+d)", name):
                return 32
            raise Unknown(f"an operand of 8 or 16 bits ({name}) in the index computation of the jump at "
                          f"{lib.short}+{at:#x}")

        def put(name, value):
            regs.pop(canon(name), None)
            if value is not None:
                regs[canon(name)] = value % (1 << width(name))

        def get(name):
            v = regs.get(canon(name))
            return None if v is None else v % (1 << width(name))

        while True:
            steps += 1
            if steps > 256 or k >= len(code):
                raise Unknown(f"the index computation of {lib.short}+{at:#x} does not reach the jump")
            a2, o2, args2 = code[k]
            ops = operands(args2)
            if k == i:
                target = get(jump_reg)
                if target is None:
                    raise Unknown(f"the jump at {lib.short}+{at:#x} uses a register not known on a path")
                return target
            unknown_ins = Unknown(f"'{o2} {args2}' at {lib.short}+{a2:#x} in the index computation of the "
                                  f"jump at {lib.short}+{at:#x}")
            rr = re.fullmatch(r"(%\w+),(%\w+)", ops)
            if o2.startswith("j"):
                if o2 in ("jmp", "jmpq"):
                    taken = True
                else:
                    if flags is None:
                        raise Unknown(f"the branch at {lib.short}+{a2:#x} tests flags not set by a compare "
                                      "of known values")
                    zf, cf = flags
                    taken = {"je": zf, "jz": zf, "jne": not zf, "jnz": not zf, "ja": not cf and not zf,
                             "jnbe": not cf and not zf, "jae": not cf, "jnb": not cf, "jnc": not cf, "jb": cf,
                             "jc": cf, "jnae": cf, "jbe": cf or zf, "jna": cf or zf}.get(o2)
                    if taken is None:
                        raise unknown_ins
                if not taken:
                    k += 1
                    continue
                to = int(args2.split()[0], 16)
                if not (low < to <= high):
                    return None  # leaves: this path does not reach the jump
                k = index[to]
                continue
            if o2 in ("cmp", "cmpl", "cmpq") and rr:
                w = width(rr.group(1))
                if width(rr.group(2)) != w:
                    raise unknown_ins
                x, y = get(rr.group(1)), get(rr.group(2))
                flags = None if x is None or y is None else (x == y, x > y)  # of y - x, unsigned
            elif o2 in ("xchg", "xchgl", "xchgq") and rr:
                x, y = get(rr.group(1)), get(rr.group(2))
                put(rr.group(1), y)
                put(rr.group(2), x)
            elif o2 in ("mov", "movl", "movq") and rr:
                put(rr.group(2), get(rr.group(1)))
            elif o2 in ("sub", "subl", "subq") and rr:
                x, y = get(rr.group(1)), get(rr.group(2))
                put(rr.group(2), None if x is None or y is None else y - x)
                flags = None
            elif o2 in ("lea", "leal", "leaq"):
                lr = re.fullmatch(r"(-?0x[0-9a-f]+|-?\d+)?\((%\w+)(?:,(%\w+),(\d))?\),(%\w+)", ops)
                rip = re.search(r"\(%rip\)[^#]*#\s*([0-9a-f]+)", args2)
                if rip and lr:
                    put(lr.group(5), int(rip.group(1), 16))
                elif lr:
                    x = get(lr.group(2))
                    y = get(lr.group(3)) if lr.group(3) else 0
                    put(lr.group(5), None if x is None or y is None else
                        x + int(lr.group(1) or "0", 0) + y * int(lr.group(4) or 1))
                else:
                    raise unknown_ins
            elif o2 == "movslq":
                lr = re.fullmatch(r"\((%\w+),(%\w+),4\),(%\w+)", ops)
                if not lr:
                    raise unknown_ins
                x, y = get(lr.group(1)), get(lr.group(2))
                put(lr.group(3), None if x is None or y is None else
                    int.from_bytes(lib.read_only(x + 4 * y, 4), "little", signed=True))
            elif o2 in ANY_FLAGS_KEPT:
                pass  # reads, or writes only vector registers; the flags stay
            else:
                raise unknown_ins
            k += 1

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
        frozen = frozenset((r, frozenset(w if isinstance(w, int) else (w[0], w[1].path, w[2]) for w in ws))
                           for r, ws in (args or {}).items())
        key = (lib.path, addr, entry)
        # How often each routine of --depth is active: a walk's result
        # depends on it.
        active = tuple(sum(1 for k, _, _ in self.stack if k[:2] == d) for d in sorted(self.depths))
        if (lib.path, addr) in self.depths and \
                sum(1 for k, _, _ in self.stack if k[:2] == (lib.path, addr)) >= self.depths[(lib.path, addr)]:
            # One more activation than the user's depth: assumed not taken.
            self.skipped.add("depth")
            return 0
        memo_key = (key, frozen, active)
        if memo_key in self.memo:
            self.skipped |= self.skips.get(memo_key, frozenset())
            return self.memo[memo_key]
        name = lib.name(addr) if entry == addr else f"{lib.name(addr)}+{entry - addr:#x}"
        keys = [k for k, _, _ in self.stack]
        if key in keys and any(k[:2] in self.depths for k in keys[keys.index(key):] + [key]):
            pass  # a cycle through a routine of --depth: walked again, up to its depth
        elif key in keys:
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
        skipped_before, self.skipped = self.skipped, set()
        outer, self.tainted = self.tainted, set()
        try:
            result = self.walk(lib, addr, entry, name, args or {}, departure)
            left_out = frozenset(self.skipped)
        finally:
            self.stack.pop()
            self.skipped |= skipped_before
            tainted = self.tainted
            self.tainted = outer | tainted
        self.open_heads.discard(key)
        # A result that leaned on an open cycle is complete only at its head;
        # one that leaned on a decision in progress is not kept.
        if not (self.open_heads - heads_before) and not tainted:
            self.memo[memo_key] = result
            self.skips[memo_key] = left_out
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
            joined = {r: regs[r] | state[2][r] for r in regs
                      if r in state[2] and len(regs[r] | state[2][r]) <= MAX_VALUES}
            new = (off, rbp if rbp == state[1] else None, joined)
            if new != states[i]:
                states[i] = new
                work.append(i)

        pads = lib.landing_pads(addr)
        seeded = {}  # call -> the state its pads were seeded with
        while True:
            if not work:
                # SLV-251: a landing pad runs when a call in its range
                # throws, with %rsp and the callee-saved registers as at that
                # call (the unwinder sets the others).
                for i in [i for i in states if code[i][1].startswith("call") and seeded.get(i) != states[i]]:
                    seeded[i] = states[i]
                    ret = code[i + 1][0] if i + 1 < len(code) else end
                    for lo, hi, pad in pads:
                        if lo <= ret - 1 < hi:
                            if pad not in index:
                                raise Unknown(f"{name}: the landing pad {pad:#x} is no instruction of the function")
                            off, rbp, regs = states[i]
                            meet(index[pad], (off, rbp, {r: v for r, v in regs.items() if r in CALLEE_SAVED}),
                                 code[i][0])
                if not work:
                    break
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
            if trap(op):
                continue
            if op.startswith("call") and self.new_handler_call(lib, code, i):
                # Left out (-nohandler): pork uses the line only when the
                # program installs no handler. Then the allocation is retried.
                self.skipped.add("nohandler")
                for r in CALLER_SAVED:
                    regs.pop(r, None)
                for k in nxt:
                    meet(k, (off, rbp, regs), at)
                continue
            if op.startswith("call") or op.startswith("j"):
                targets = self.indirect(lib, code[i], regs, name, start, end)
                computed = []
                if isinstance(targets, tuple):
                    targets, computed = targets
                    local = False
                elif targets == "computed":
                    # A computed jump inside the function (base + bounded index).
                    try:
                        computed, targets, local = self.computed(lib, code, i, start, end, name), [], False
                    except Unknown as e:
                        try:
                            computed = self.enumerated_targets(lib, code, i, start, end)
                            targets, local = [], False
                        except Unknown as e2:
                            raise Unknown(f"the values of the register the jmp at {lib.short}+{at:#x} uses are "
                                          f"not known on every path to it ({e}; {e2})") from None
                elif targets is None:
                    where = self.target(lib, code[i], start, end)
                    targets = [where] if where is not None else []
                    local = where is None
                else:
                    local = False
                passed = {r: ws for r, ws in regs.items() if r in ARGUMENT_REGISTERS}
                if any(self.is_fatal(w) for w in targets):
                    # The fatal-error path is assumed not taken (-nonfatal).
                    self.skipped.add("nonfatal")
                    targets = [w for w in targets if not self.is_fatal(w)]
                # A throw: the unwinder runs here (`throws`, its use is
                # pork's `unwind` line); only the call's return address is
                # counted.
                unwinds = [self.unwinder(w) for w in targets]
                if any(unwinds):
                    self.skipped.add("throws")
                    best = max(best, off + (R if op.startswith("call") else 0))
                    targets = [w for w, u in zip(targets, unwinds) if not u]
                    if op.startswith("call") and not targets:
                        departure[0] = off
                        for r in CALLER_SAVED:
                            regs.pop(r, None)
                        if any(u != "_Unwind_Resume" for u in unwinds if u):
                            for k in nxt:
                                meet(k, (off, rbp, regs), at)
                        continue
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
            # A load of one of rtld's mutex hooks: the values rtld stores there.
            load = re.fullmatch(r"-?0x[0-9a-f]+\(%rip\),(%\w+)\s+#\s*([0-9a-f]+)\s*(?:<.*>)?", code[i][2].strip())
            if op in ("mov", "movq") and load and FAMILY.get(load.group(1)) == load.group(1) and \
                    "__tls_get_addr" in lib.exports:
                mutex = self.rtld_mutex(lib).get(int(load.group(2), 16))
                if mutex is not None:
                    regs[load.group(1)] = {("rtldmutex", lib, mutex)}
            for k in nxt:
                meet(k, (off, rbp, regs), at)
        return best

    def can_return(self, where):
        """Whether a call of where can return: some path from its entry
        reaches a ret, a jump out to a function that can return, or
        something the walk cannot follow. A function being decided, or one
        whose code cannot be read, counts as able to return; so does every
        IFUNC implementation. Only the answer "cannot" removes a path."""
        outer = None
        try:
            if where[0] == "import":
                lib, addr = self.export(where[1])
                where = ("ifunc", lib, addr) if addr in lib.ifuncs else ("fn", lib, addr)
            if where[0] in ("ifunc", "rtldmalloc", "rtldmutex"):
                return True
            if self.unwinder(where):
                return self.unwinder(where) != "_Unwind_Resume"
            if self.ends_program(where):
                return False
            lib, addr = where[1], where[2]
            entry = where[3] if len(where) > 3 else addr
            key = (lib.path, addr, entry)
            if key in self.returning:
                return self.returning[key]
            self.returning[key] = True  # while it is being decided
            outer, self.tainted = self.tainted, set()
            seen_calls = set()
            code = lib.disassemble(addr)
            start, end = addr, addr + lib.size_at[addr]
            index = {ins[0]: i for i, ins in enumerate(code)}
            seen, work, result = set(), [index[entry]], False
            pads = lib.landing_pads(addr)
            while (work or any(code[i][1].startswith("call") and i not in seen_calls for i in seen)) and not result:
                if not work:
                    # A landing pad of a call reached (also of one that
                    # cannot return: what it calls may throw).
                    for i in [i for i in seen if code[i][1].startswith("call") and i not in seen_calls]:
                        seen_calls.add(i)
                        ret = code[i + 1][0] if i + 1 < len(code) else end
                        work.extend(index[pad] for lo, hi, pad in pads if lo <= ret - 1 < hi and pad in index)
                    continue
                i = work.pop()
                if i >= len(code):
                    result = True  # runs on past its end
                    continue
                if i in seen:
                    continue
                seen.add(i)
                at, op, operands = code[i]
                if op.startswith(("ret", "iret", "sysret")):
                    result = True
                elif op.startswith("call"):
                    if self.can_return(self.target(lib, code[i], start, end)):
                        work.append(i + 1)
                elif trap(op):
                    pass  # the path ends here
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
            tainted = self.tainted
            self.tainted = outer | tainted
            if tainted:
                del self.returning[key]
            else:
                self.returning[key] = result
            return result
        except (Unknown, KeyError, ValueError):
            if outer is not None:
                self.tainted |= outer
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

    def indirect(self, lib, ins, regs, name, start=0, end=0):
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
        # Zero (a null pointer) runs no code: the call or jump faults. An
        # integer is an address in lib: a function, or, for a jump, an
        # instruction of this function (a jump inside it).
        targets, local = [], []
        for w in regs[reg]:
            if not isinstance(w, int):
                targets.append(w)
            elif w == 0:
                continue
            elif w in lib.functions:
                targets.append(("ifunc", lib, w) if w in lib.ifuncs else ("fn", lib, w))
            elif op.startswith("j") and start <= w < end:
                local.append(w)
            else:
                raise Unknown(f"the {op} at {lib.short}+{at:#x} can reach {w:#x}, which is no "
                              + ("instruction of the function nor a function" if op.startswith("j") else "function"))
        return sorted(targets, key=lambda w: (w[1].path, w[2])), sorted(local)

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
        value = Walker.value(lib, op, raw, parts, last, dest, regs)
        if value is None or len(value) > MAX_VALUES:
            regs.pop(dest, None)
        else:
            regs[dest] = value

    @staticmethod
    def value(lib, op, raw, parts, last, dest, regs):
        """The set of values dest holds after op, or None when not known.
        A value is a function (("fn" | "ifunc", lib, addr)) or an integer
        (an address in lib, or a small number). Integers are computed in
        the width written: a 32-bit write clears the upper half; an 8- or
        16-bit write keeps it, so it is not known."""
        if last == dest:
            mask = (1 << 64) - 1
        elif last.startswith("%e") or last.endswith("d"):
            mask = (1 << 32) - 1
        else:
            return None
        ints = lambda vs: vs is not None and all(isinstance(v, int) for v in vs)
        get = lambda r: regs.get(FAMILY.get(r))
        src_text = parts.rsplit(",", 1)[0].strip() if "," in parts else ""
        m = re.match(r"-?0x[0-9a-f]+\(%rip\),(%\w+)\s+#\s*([0-9a-f]+)", raw)
        if op.startswith("lea") and m and mask == (1 << 64) - 1:
            to = int(m.group(2), 16)
            if to in lib.functions:
                return {("ifunc", lib, to) if to in lib.ifuncs else ("fn", lib, to)}
            return {to}
        imm = re.fullmatch(r"\$(0x[0-9a-f]+|-?\d+)", src_text)
        imm = signed(int(imm.group(1), 0)) if imm else None
        old = get(last)
        # Zero (a null function pointer runs no code), a constant, a copy.
        if op.startswith("xor") and FAMILY.get(src_text) == dest:
            return {0}
        if op.startswith("mov") and not op.startswith(("movs", "movz")) and imm is not None:
            return {imm & mask}
        if op in ("mov", "movl", "movq") and FAMILY.get(src_text) is not None:
            vs = get(src_text)
            if vs is None or (mask != (1 << 64) - 1 and not ints(vs)):
                return None
            return {v & mask if isinstance(v, int) else v for v in vs}
        # A mask bounds the register whatever it held: 0..m.
        if op.startswith("and") and imm is not None and 0 <= imm < MAX_VALUES:
            return {v & imm for v in old} if ints(old) else set(range(imm + 1))
        if op.startswith(("shl", "sal")) and imm is not None and ints(old):
            return {(v << imm) & mask for v in old}
        if op.startswith("add") and ints(old) and FAMILY.get(src_text) == dest:
            return {(v + v) & mask for v in old}  # one register, one value
        if op.startswith("add") and ints(old):
            other = {imm} if imm is not None else get(src_text)
            if ints(other) and len(old) * len(other) <= MAX_VALUES:
                return {(a + b) & mask for a in old for b in other}
            return None
        lm = re.fullmatch(r"(-?0x[0-9a-f]+)?\((%\w+)?(?:,(%\w+),(\d))?\)", src_text)
        if op.startswith("lea") and lm and lm.group(2) != "%rip":
            disp = signed(int(lm.group(1), 0)) if lm.group(1) else 0
            base = get(lm.group(2)) if lm.group(2) else {0}
            index = get(lm.group(3)) if lm.group(3) else {0}
            scale = int(lm.group(4)) if lm.group(4) else 1
            if lm.group(2) and lm.group(3) and FAMILY.get(lm.group(2)) == FAMILY.get(lm.group(3)) and ints(base):
                return {(v + v * scale + disp) & mask for v in base}  # one register, one value
            if ints(base) and ints(index) and len(base) * len(index) <= MAX_VALUES:
                return {(b + i * scale + disp) & mask for b in base for i in index}
        return None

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
        # Aligning down to 2^k takes at most 2^k - 1 bytes: counted as that
        # many, a bound above the true one (the frame pointer's restore
        # makes the offset exact again).
        m = re.match(r"\$(0x[0-9a-f]+|-?\d+),%rsp$", args)
        if m and op.startswith("and"):
            mask = signed(int(m.group(1), 0))
            if mask < 0 and (-mask & (-mask - 1)) == 0:
                return -mask - 1
        raise Unknown(f"%rsp written by '{op} {args}' at {lib.short}+{at:#x}")


def keyword(base, left_out):
    """`stack` or `inserted` with `-nonfatal`, `-nohandler`, `-depth`, `-rtldmalloc` (in that order) for what
    was left out or assumed."""
    return base + "".join("-" + f for f in ("nonfatal", "nohandler", "depth", "rtldmalloc", "rtldmutex")
                          if f in left_out)


def depth_key(libs, routine):
    """The (path, address) of a --depth routine: an exported name, or the
    tool's address form <library>+0x<address> for a function without one."""
    m = re.fullmatch(r"(.+)\+0x([0-9a-f]+)", routine)
    if m:
        for lib in libs:
            if lib.short == m.group(1) and int(m.group(2), 16) in lib.functions:
                return lib.path, int(m.group(2), 16)
        raise Unknown(f"--depth: {routine} is no function start of the libraries read")
    for lib in libs:
        if routine in lib.exports:
            return lib.path, lib.exports[routine]
    raise Unknown(f"--depth: {routine} is in none of the libraries read")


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
    ap.add_argument("--count-fatal-paths", action="store_true",
                    help="walk the routines that only end the program, too, instead of assuming they "
                         "are not called (lines then have the plain `stack` and `inserted` keywords)")
    ap.add_argument("--depth", nargs=2, action="append", default=[], metavar=("ROUTINE", "N"),
                    help="bound the call cycles through ROUTINE (an exported name, or <library>+0x<address> "
                         "as the reasons print it) to N activations of it at once; the lines this changes "
                         "get `-depth`, and a `depth ROUTINE N` line is written")
    a = ap.parse_args()
    libs = [Library(p) for p in (a.lib or default_libs())]
    walker = Walker(libs, fatal=not a.count_fatal_paths)
    for routine, n in a.depth:
        if not n.isdigit() or int(n) < 1:
            ap.error(f"--depth {routine} {n}: N is a whole number of at least 1")
        try:
            walker.depths[depth_key(libs, routine)] = int(n)
        except Unknown as e:
            ap.error(str(e))
    print("# Computed by tools/stack_summary.py from:")
    for lib in libs:
        print(f"#   {lib.path}")
    for routine, n in a.depth:
        print(f"depth {routine} {int(n)}")
    unknown = 0
    for name in a.names or DEFAULT_NAMES:
        try:
            walker.skipped = set()
            bound = walker.bound_of(("import", name))
            print(f"{keyword('stack', walker.skipped)} {name} {bound}")
            if "throws" in walker.skipped:
                print(f"throws {name}")
        except Unknown as e:
            unknown += 1
            print(f"stack_summary: {name}: unknown: {e}", file=sys.stderr)
    inserted, left_out = 0, set()
    for name in a.inserted or DEFAULT_INSERTED:
        try:
            walker.skipped = set()
            bound = walker.bound_of(("import", name))
            if "throws" in walker.skipped:
                raise Unknown("it may throw, and the `inserted` line has no room for the unwinder")
            left_out |= walker.skipped
            inserted = None if inserted is None else max(inserted, bound)
        except Unknown as e:
            print(f"stack_summary: inserted: unknown: {name}: {e}", file=sys.stderr)
            if inserted is not None:
                unknown += 1
            inserted = None
    if inserted is not None:
        print(f"{keyword('inserted', left_out)} {inserted}")
    return 1 if unknown else 0


if __name__ == "__main__":
    sys.exit(main())
