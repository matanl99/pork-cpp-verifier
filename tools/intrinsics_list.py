#!/usr/bin/env python3
"""Write summaries/intrinsics.txt: the x86 intrinsics of clang's headers that
are value operations (STN-269).

Runs clang's preprocessor on <x86intrin.h> and <immintrin.h> and reads every
intrinsic defined there, a static inline function or a function-like macro
of a header in clang's resource directory. An intrinsic is listed when no
parameter and not its result is a pointer, it does not read or write
processor state (STATE), and its result has no undefined lanes (a name with
`undefined`, a body that uses __builtin_nondeterministic_value or an
__builtin_ia32_undef builtin, or a shuffle lane -1). A macro is listed when
it is an expression (no statement) and names no excluded intrinsic. Run it again when clang's headers change:

    tools/intrinsics_list.py [clang] > summaries/intrinsics.txt
"""
import re
import subprocess
import sys

# Intrinsics that read or write processor state, or wait, or order memory.
STATE = re.compile(r"^(_mm_getcsr|_mm_setcsr|_mm_[slm]fence|_mm_pause|__rdtsc|__rdtscp|_rdtsc|_rdtscp|_rdrand\w*|"
                   r"_rdseed\w*|_mm_monitor\w*|_mm_mwait\w*|_xbegin|_xend|_xabort|_xtest|_mm_clflush\w*|"
                   r"_mm_prefetch\w*|_m_prefetch\w*|_mm_empty|_m_empty|_mm_sfence|__builtin_ia32_\w+|"
                   r"_MM_GET_\w+|_MM_SET_\w+|_readfsbase\w*|_readgsbase\w*|_writefsbase\w*|_writegsbase\w*|"
                   r"_fxsave\w*|_fxrstor\w*|_xsave\w*|_xrstor\w*|_tile\w*|__tile\w*|_serialize|_ptwrite\w*|"
                   r"_umonitor|_umwait|_tpause|_enqcmd\w*|_senduipi|_clui|_stui|_testui|_wbinvd|_wbnoinvd|"
                   r"_invpcid|_incssp\w*|_rdssp\w*|_saveprevssp|_rstorssp|_wrss\w*|_wruss\w*|_setssbsy|"
                   r"_clrssbsy|_rdpid\w*|_rdpkru\w*|_wrpkru\w*|_cldemote|_directstore\w*|_movdir64b|"
                   r"_mm_stream\w*|_mm256_stream\w*|_mm512_stream\w*|_m_maskmovq|_mm_maskmove\w*|"
                   r"_hreset|__rdpmc|_rdpmc|__rdpru|__readeflags|__writeeflags|_urdmsr|_uwrmsr|_cldemote|_mm_cldemote|"
                   r"_aesdec\w*kl\w*|_aesenc\w*kl\w*|_mm_loadiwkey|_encodekey\w*|_xgetbv|_xsetbv)$")

def decl_file(line, last):
    """The file of a declaration's own place: the first place on its line."""
    f = re.search(r"<([^:<>, ]+\.h):\d+:\d+", line)
    return f.group(1) if f else last


def main():
    clang = sys.argv[1] if len(sys.argv) > 1 else "clang"
    src = "#include <x86intrin.h>\n#include <immintrin.h>\n"
    pre = subprocess.run([clang, "-E", "-dD", "-x", "c", "-", "-o", "-"], input=src, capture_output=True,
                         text=True, check=True).stdout
    names = set()
    excluded = set()
    macros = {}
    current = ""
    in_resource = False
    for line in pre.splitlines():
        m = re.match(r'^# \d+ "([^"]+)"', line)
        if m:
            current = m.group(1)
            in_resource = "/lib/clang/" in current and "/include/" in current
            continue
        if not in_resource:
            continue
        d = re.match(r"^#define\s+(_mm\w*|_m_\w*|_\w+)\((.*?)\)\s*(.*)$", line)
        if d:
            name, body = d.group(1), d.group(3)
            macros[name] = body
            # A double underscore names a helper of the headers (__trunc64),
            # not an intrinsic; -1 in a shuffle leaves a lane undefined.
            if (STATE.match(name) or "undefined" in name or name.startswith("__") or
                    "__builtin_nondeterministic_value" in body or "__builtin_ia32_undef" in body or
                    ("__builtin_shufflevector" in body and re.search(r",\s*-1\s*[,)]", body))):
                excluded.add(name)
            elif re.search(r"\*\s*\)", body):  # a cast to a pointer: a load, store or gather
                excluded.add(name)
            elif ";" in body or re.match(r"\s*do\b", body):  # a statement (_MM_TRANSPOSE4_PS), not a value
                excluded.add(name)
            elif name.startswith("_"):
                names.add(name)
            continue
    # The functions, from clang's AST: a top-level static inline function.
    dump = subprocess.Popen([clang, "-fsyntax-only", "-Xclang", "-ast-dump", "-fno-color-diagnostics", "-x", "c", "-"],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    dump.stdin.write(src)
    dump.stdin.close()
    decl = re.compile(r"^[|`]-FunctionDecl .* (?:used |referenced )?(_\w+) '([^']*)'(?:\:'[^']*')? static inline")
    current = None
    shuffle = False
    file = ""
    for line in dump.stdout:
        # A place names its file when the file changes from the last place
        # the dump printed, on any line.
        for f in re.finditer(r"[<, ]([^:<>, ]+\.h):\d+:\d+", line):
            file = f.group(1)
        if line.startswith(("|-", "`-")):
            current = None
            if "/lib/clang/" not in decl_file(line, file):  # glibc's headers, included by mm_malloc.h
                continue
        m = decl.match(line)
        if not m:
            # A body that leaves lanes unspecified (the upper half of a
            # 128-to-256-bit cast) or undefined.
            if current and ("__builtin_nondeterministic_value" in line or "__builtin_ia32_undef" in line):
                excluded.add(current)
            # A negative constant lane of a shuffle leaves the lane undefined
            # (_mm256_castbf16128_pbh256).
            if current and "ShuffleVectorExpr" in line:
                shuffle = True
            if current and shuffle and re.search(r"value: Int -\d", line):
                excluded.add(current)
            continue
        name, ty = m.group(1), m.group(2)
        current = name
        shuffle = False
        # A value operation has a result: a void intrinsic acts on the processor.
        if STATE.match(name) or "undefined" in name or "*" in ty or ty.startswith("void "):
            excluded.add(name)
        else:
            names.add(name)
    dump.wait()
    # A macro that names an excluded intrinsic or macro is excluded too
    # (_mm_load_pd1 is _mm_load1_pd; a gather macro hands its base address
    # to another macro), to a fixed point.
    changed = True
    while changed:
        changed = False
        for name, body in macros.items():
            if name not in excluded and any(t in excluded for t in re.findall(r"\b_\w+", body)):
                excluded.add(name)
                changed = True
    names -= excluded
    print("# The x86 intrinsics of clang's headers that are value operations (STN-269):")
    print("# no pointer parameter or result, no processor state, every lane defined.")
    print("# Generated by tools/intrinsics_list.py from clang's <x86intrin.h> and")
    print("# <immintrin.h>; an intrinsic not here is rejected with a reason that names it.")
    for n in sorted(names):
        print(n)

if __name__ == "__main__":
    main()
