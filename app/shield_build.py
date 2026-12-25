"""Build or reproduce a small, closed x86-64 Linux delivery for Shield."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))  # -I leaves out the script's directory
import contract_proof  # noqa: E402


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def run(directory, *args, data=None, timeout=90):
    p = subprocess.run(args, cwd=directory, input=data, capture_output=True, timeout=timeout)
    require(p.returncode == 0, f"{args[0]} failed: {p.stderr.decode(errors='replace')}")
    return p.stdout


def digest(data):
    return hashlib.sha256(data).hexdigest()


def encode(value):
    return json.dumps(value, sort_keys=True, indent=2).encode()


# The format of inventory.json, as docs/shield.md "The inventory" describes
# it and app/ShieldInventory.cpp reads it. A key added, removed or given
# another meaning is a new number.
FORMAT = 1


# SHD-15: the implementation namespaces of the standard library (std,
# __gnu_cxx, __cxxabiv1), by the Itanium name, also for local entities of
# their functions (_ZZ).
STD = re.compile(r"_ZZ?(St|N[rVKRO]*St|N[rVKRO]*9__gnu_cxx|N[rVKRO]*10__cxxabiv1|9__gnu_cxx)")


def symbols(work, obj, stdlib=False, weak=False):
    """The product functions of an object. With a standard library, the
    instances of std templates and inline functions are code of the object
    too, but no product functions (SHD-15). So are a C++ product's inline
    functions without one (weak): the walk of classify accounts for them."""
    code, product = {}, []
    for line in run(work, "llvm-nm", "--defined-only", "--format=posix", obj).decode().splitlines():
        name, kind, offset, size = line.split()
        if kind in "Tt" or ((stdlib or weak) and kind == "W"):
            require(name not in code and int(offset, 16) == 0, f"ambiguous symbol {name}")
            code[name] = int(size, 16)
            if kind in "Tt" and not (stdlib and STD.match(name)):
                product.append(name)
    sections = {}
    for line in run(work, "llvm-objdump", "-h", obj).decode().splitlines():
        if line.endswith("TEXT"):
            _, section, size, _, _ = line.split()
            if int(size, 16):
                require(section.startswith(".text.") and section not in sections,
                        f"unsupported executable section in {obj}")
                sections[section] = int(size, 16)
    require(code and {".text." + k: v for k, v in code.items()} == sections,
            f"unaccounted code or unsupported inline definitions in {obj}")
    return sorted(product)


# An explicit external entry point avoids implicit runtime objects.
START = b""".text
.globl _start
_start:
  call main
  mov %eax,%edi
  mov $60,%eax
  syscall
"""


# pork's runtime: the C library functions a product may need without a C
# library, each with the meaning its proof establishes (C11 7.24).
RUNTIME = {
    "memcpy": "the n bytes at d are those at s (7.24.2.1), nothing else written, returns d",
    "memmove": "the n bytes at d are those at s before the call, also when they overlap (7.24.2.2), "
               "nothing else written, returns d",
    "memset": "the n bytes at d are (unsigned char)c (7.24.6.1), nothing else written, returns d",
    "__assert_fail": "does not return: stops the program with a trap (<assert.h>)",
}
RUNTIME_NOT_STONE = "defines a reserved C library name and takes void* (STN-248), so it is proved, not analysed"
APP = Path(__file__).resolve().parent


def runtime_unit(work, flags):
    """Build app/shield_runtime.c freestanding and prove it for every length.

    The proofs follow contract_proof: each must hold, and each mutant in
    shield_runtime_mutants.json, a broken body, must fail it."""
    source = APP / "shield_runtime.c"
    proof = APP / "shield_runtime_proof.c"
    mutants = APP / "shield_runtime_mutants.json"
    rflags = [f for f in flags if not f.startswith("-std=")] + ["-std=c11", "-ffreestanding"]
    command = ["clang", *rflags, "-c", str(source), "-o", "runtime.o"]
    run(work, *command)
    require(symbols(work, "runtime.o") == sorted(RUNTIME), "unexpected pork runtime functions")
    prover = run(work, "cbmc", "--version").decode().split()[0]
    broken = json.loads(mutants.read_text())
    proved = ("memcpy", "memmove", "memset")
    require(sorted(broken) == sorted(proved), "mutants for other functions than the proved ones")
    for name in proved:
        try:
            contract_proof.prove(work / "proofs", proof, source, name, broken[name])
        except contract_proof.ProofError as error:
            raise ValueError(f"pork runtime proof of {name}: {error}")
    hashes = [digest(run(work, "clang", *rflags, "-E", str(source)))]
    return command, prover, hashes, digest(source.read_bytes()), digest(proof.read_bytes() + mutants.read_bytes())


def check_runtime_calls(work):
    """The linked runtime calls nothing: no loop became a call of itself."""
    text = run(work, "llvm-objdump", "-d", "--no-show-raw-insn",
               "--disassemble-symbols=" + ",".join(sorted(RUNTIME)), "product").decode()
    require(all(f"<{name}>:" in text for name in RUNTIME), "pork runtime functions missing from the product")
    mnemonics = [m.group(1) for m in re.finditer(r"^\s*[0-9a-f]+:\s+(\S+)", text, re.M)]
    require(mnemonics and not any(m.startswith("call") for m in mnemonics), "pork runtime makes a call")
    require("ud2" in mnemonics, "pork runtime __assert_fail does not trap")


# SHD-15, SHD-16: a product that links the standard library starts as the
# C library starts a program, and links the library's archives statically.
STARTUP = ["crt1.o", "crti.o", "crtbeginT.o"]
FINISH = ["crtend.o", "crtn.o"]
LIBRARIES = {"glibc": ["libgcc.a", "libgcc_eh.a", "libc.a"],
             "libstdc++": ["libstdc++.a", "libgcc.a", "libgcc_eh.a", "libc.a"]}
STARTUP_NOTE = "crt1.o, crti.o, crtbeginT.o, crtend.o, crtn.o (C library startup and exit)"


# SHD-15, class 4: what the compiler emits for the language itself.
SUPPORT = {"__clang_call_terminate", "__gxx_personality_v0", "_ZSt9terminatev", "memcpy", "memmove", "memset",
           "__divti3", "__udivti3", "__modti3", "__umodti3"}
SUPPORT_PREFIX = ("__cxa_", "_Unwind_", "_Znwm", "_Znam", "_ZdlPv", "_ZdaPv")
# SHD-16: the C++ support library's names (libsupc++ and the unwinder),
# which only a standard library supplies: a freestanding C++ product
# defines what it uses of them itself.
CXX_SUPPORT = ("__cxa_", "_Unwind_", "_Znwm", "_Znam", "_ZdlPv", "_ZdaPv", "__gxx_personality_v0",
               "_ZSt9terminatev", "__clang_call_terminate")


def freestanding(work, objects):
    """SHD-16: C++ without a standard library refers to no C++ support
    name the product's objects do not define (a pure virtual function's
    entry, operator delete of a deleting destructor)."""
    defined = {line for obj in objects
               for line in run(work, "llvm-nm", "--defined-only", "--extern-only", "--format=just-symbols",
                               obj).decode().splitlines()}
    for obj in objects:
        refs = {line.split()[-1] for line in run(work, "llvm-nm", "--undefined-only", obj).decode().splitlines()}
        support = sorted(r for r in refs if r.startswith(CXX_SUPPORT) and r not in defined)
        require(not support, f"{obj} refers to the C++ support library ({', '.join(support)}), which a product "
                             "without a standard library does not have: define them in the product's sources, "
                             "or name the standard library in the plan")


# Virtual tables, type information and guard variables: data.
DATA_NAME = re.compile(r"_Z(T[VISTHWTC]|GV)")


def code_graph(work, obj):
    """The object's symbols (section, binding, code or data) and, per
    section, what its relocations refer to."""
    section_of, kind = {}, {}
    for line in run(work, "llvm-objdump", "-t", obj).decode().splitlines():
        m = re.match(r"^[0-9a-f]{16} (.{7}) (\S+)\t[0-9a-f]+ (?:\.hidden )?(\S+)$", line)
        if not m or m.group(2) == "*UND*" or m.group(1)[6] in "df":
            continue
        flags, section, name = m.groups()
        section_of[name] = section
        kind[name] = ("weak" if flags[1] == "w" else "strong", "code" if flags[6] == "F" else "data")
    edges, current = {}, None
    for line in run(work, "llvm-objdump", "-r", obj).decode().splitlines():
        if m := re.match(r"RELOCATION RECORDS FOR \[(\S+)\]:", line):
            current = edges.setdefault(m.group(1), set())
        elif current is not None and (m := re.match(r"[0-9a-f]+\s+\S+\s+(\S+?)(?:[+-]0x[0-9a-f]+)?$", line)):
            current.add(m.group(1))
    return section_of, kind, edges


def classify(work, obj, product, own):
    """SHD-15 for the code of one object. Per product function, from its
    code and the data it refers to: the entries, library functions it
    refers to directly (class 2); the project code outside the inventory
    it reaches, also through std code (class 6). And the std code that
    covered std code reaches (classes 3 and 5), through calls and through
    data such as virtual tables. And per product function the code it
    reaches whose name is in std's namespaces: code the project defines
    there (a specialization of std::less) has such a name too, and only
    the analysis can tell it from the library's. A product function stops the walk: it is
    analysed itself. The unwind tables (.eh_frame) are not followed.

    The same for each other function of the object that the walks reach
    (inline): whether it is the project's code with a verdict of its own
    (an inline method, a specialization in std) or the library's, only the
    analysis tells, and the code of the project's becomes a product
    function with what its own code reaches."""
    section_of, kind, edges = code_graph(work, obj)
    code_in = {section_of[s]: s for s, (_, c) in kind.items() if c == "code"}
    implementation, reached = set(), set()

    def walk(f, record):
        entries, beyond, in_std_names = set(), set(), set()
        stack, seen = [(section_of[f], False)], set()
        while stack:
            node, in_std = stack.pop()
            if (node, in_std) in seen:
                continue
            seen.add((node, in_std))
            for t in edges.get(node, ()):
                t = code_in.get(t, t)  # a relocation against a local symbol names its section
                if t.startswith("."):  # data without a name: literals, tables
                    if t in edges and not t.startswith(".text"):
                        stack.append((t, in_std))
                elif t in own or t in SUPPORT or t.startswith(SUPPORT_PREFIX) or t == f:
                    continue
                elif t not in section_of:  # defined by the library
                    if not DATA_NAME.match(t):
                        if in_std and record:
                            implementation.add(t)
                        elif not in_std:
                            entries.add(t)
                elif kind[t][1] == "data":
                    stack.append((section_of[t], in_std))
                elif not STD.match(t):
                    if record:
                        reached.add(t)
                    beyond.add(t)
                else:
                    if record:
                        reached.add(t)
                    in_std_names.add(t)
                    if in_std and record:
                        implementation.add(t)
                    elif not in_std:
                        entries.add(t)
                    stack.append((section_of[t], True))
        return entries, beyond, in_std_names

    calls, outside, named_std = {}, {}, {}
    for f in product:
        entries, beyond, in_std_names = walk(f, True)
        if entries:
            calls[f] = sorted(entries)
        if beyond:
            outside[f] = sorted(beyond)
        if in_std_names:
            named_std[f] = sorted(in_std_names)
    # The project's virtual tables in the object are roots too: a client of
    # a library, or a dispatch elsewhere in a program, may call any entry
    # (an implicit virtual destructor is referred to by its table alone).
    # An entry the library defines would run library code no analysed
    # call names; it stops the build.
    for table in sorted(t for t, (_, c) in kind.items() if c == "data" and t.startswith("_ZTV")
                        and not STD.match("_Z" + t[4:])):
        entries, _, _ = walk(table, True)
        require(not entries, f"the virtual table {table} in {obj} names library code: {', '.join(sorted(entries))}")
    # Each reached function is walked too, to a fixpoint: a function the
    # project's inline code reaches (a constructor calling an inline
    # helper) is reached as well.
    inline, todo = {}, sorted(reached)
    while todo:
        f = todo.pop()
        if f in inline:
            continue
        entries, beyond, in_std_names = walk(f, True)
        inline[f] = {"calls": sorted(entries), "outside": sorted(beyond), "std_code": sorted(in_std_names),
                     "std": bool(STD.match(f))}
        todo.extend(sorted(t for t in beyond | in_std_names if t not in inline))
    other = {s for s, (_, c) in kind.items() if c == "code" and s not in product}
    unreached = sorted(other - reached - SUPPORT)
    require(not unreached, f"code no product function reaches in {obj}: {', '.join(unreached)}")
    return calls, outside, implementation, named_std, inline


THUNK = re.compile(r"_ZT(h|v)(n?\d+_)(n?\d+_)?(.+)$")


def thunks(work, obj):
    """SHD-15: the this-adjusting thunks of the object (a class with two
    bases that have virtual functions), each with the function it
    forwards to. A thunk counts as part of that function when its machine
    code does nothing else: it only moves values between registers and
    the stack frame, adjusts registers by constants or through a load
    (the offset a virtual thunk reads from the table), and ends in a jump
    to the function its name gives, the one relocation of its section.
    Anything else, such as a call or a store outside the frame, leaves it
    a gap. A covariant thunk (_ZTc) adjusts the result after a call and
    is never one."""
    section_of, kind, edges = code_graph(work, obj)
    out = {}
    for name, (_, c) in kind.items():
        m = THUNK.match(name)
        if c != "code" or not m or (m.group(1) == "h" and m.group(3)):
            continue
        target = "_Z" + m.group(4)
        section = section_of[name]
        text = run(work, "llvm-objdump", "-d", "-r", "--no-show-raw-insn", "--section=" + section, obj).decode()
        lines = [line.strip() for line in text.splitlines() if re.match(r"\s+[0-9a-f]+:\s", line)]
        relocations = [line.split()[-1] for line in text.splitlines() if re.match(r"\s+[0-9a-f]+:\s+R_X86_64_", line)]
        instructions = [line.split(":", 1)[1].split() for line in lines if not re.search(r":\s+R_X86_64_", line)]
        allowed = {"pushq", "popq", "movq", "movl", "movw", "movb", "movss", "movsd", "movaps", "movups", "addq",
                   "subq", "leaq"}
        frame = r"\s*-?(0x[0-9a-f]+)?\(%(rbp|rsp)\)"
        def operands(insn):
            text = " ".join(insn[1:])
            return [o.strip() for o in text.split(",")] if "," in text else [text.strip()]
        def frame_only(insn):
            # A store goes to the thunk's own frame only.
            destination = operands(insn)[-1]
            return "(" not in destination or re.fullmatch(frame, destination)
        def fixed(insn):
            # A non-virtual thunk (_ZTh) adjusts this by its constant: it
            # reads nothing but its frame, and the one arithmetic is a
            # constant added to or subtracted from %rdi. A virtual one
            # (_ZTv) loads its offset from the table, so it may read.
            ops = operands(insn)
            if insn[0] in ("addq", "subq"):
                return len(ops) == 2 and ops[0].startswith("$") and ops[1] == "%rdi"
            if insn[0] == "leaq":
                return False
            return all("(" not in o or re.fullmatch(frame, o) for o in ops)
        ok = (instructions and instructions[-1][0] == "jmp"
              and all(i[0] in allowed and frame_only(i) and (m.group(1) == "v" or fixed(i))
                      for i in instructions[:-1])
              and relocations == [target + "-0x4"] and edges.get(section, set()) == {target})
        if ok:
            out[name] = target
    return out


def no_static_initialisation(work, obj):
    """SHD-16: the product's own objects run nothing before or after main."""
    for line in run(work, "llvm-objdump", "-h", obj).decode().splitlines():
        parts = line.split()
        require(len(parts) < 2 or not parts[1].startswith((".init_array", ".fini_array", ".ctors", ".dtors")),
                f"static initialisation in {obj} ({parts[1] if len(parts) > 1 else ''})")


def library_file(work, name):
    path = run(work, "clang", "--target=x86_64-unknown-linux-gnu", "-print-file-name=" + name).decode().strip()
    require(Path(path).is_absolute() and Path(path).is_file(), f"standard library file {name} not found")
    return str(Path(path).resolve())


def library_versions(work, stdlib):
    versions = ["glibc " + run(work, "getconf", "GNU_LIBC_VERSION").decode().split()[-1]]
    if stdlib == "libstdc++":
        gcc = run(work, "gcc", "-dumpfullversion").decode().strip()
        versions.insert(0, "libstdc++ " + gcc)
    return versions


def text_sections(work, map_file):
    """The input files of every code section the link placed, from its map."""
    files = set()
    for line in (work / map_file).read_text().splitlines():
        if m := re.match(r"\s+[0-9a-f]+\s+[0-9a-f]+\s+[0-9a-f]+\s+\d+\s+(\S.*):\((\.text[^)]*)\)$", line):
            files.add(m.group(1))
    return files


def library_product(work, plan_path, root, plan, compiler, flags, units, objects, files, inputs, record, stdlib,
                    cxx):
    """SHD-17: the archive of the plan's sources is the product. No link
    selects members, since a client may link any of them: every function of
    every member is in the inventory. The functions with external linkage
    are the interface. A reference outside the archive is a dependency:
    with a standard library in the plan, the library functions the
    analysis saw (SHD-15); without one, only what the compiler emits for
    the language (SHD-15, class 4), which the client's link supplies."""
    archive = plan.get("archive", "product.a")
    command = ["llvm-ar", "rcsD", archive, *objects]
    run(work, *command)
    record(archive)
    own = {s for obj in objects for s in units[obj]["symbols"]}
    # What any member defines, data too (a virtual table, a constant table),
    # is the library's own for the dependency check below; the functions
    # among it stay the inventory.
    defined = {line for obj in objects
               for line in run(work, "llvm-nm", "--defined-only", "--format=just-symbols", obj).decode().splitlines()
               if line}
    interface = {}
    for obj in objects:
        exported = [line.split()[0] for line in run(work, "llvm-nm", "--defined-only", "--extern-only",
                                                     "--format=posix", obj).decode().splitlines()
                    if line.split()[1] == "T" and line.split()[0] in units[obj]["symbols"]]
        for name in exported:
            require(name not in interface, f"{name} is defined in more than one member")
            interface[name] = obj
        units[obj]["interface"] = sorted(exported)
    std = None
    if stdlib:
        libraries = [library_file(work, name) for name in LIBRARIES[stdlib]]
        std = dict(library=stdlib, versions=library_versions(work, stdlib),
                   files={p: digest(Path(p).read_bytes()) for p in libraries}, members=[])
        implementation = set()
        for obj in objects:
            (units[obj]["calls"], units[obj]["outside"], reached, units[obj]["std_code"],
             units[obj]["inline"]) = classify(work, obj, units[obj]["symbols"], own)
            implementation |= reached
        std["implementation"] = sorted(implementation)
        # Nothing is linked, so the named library's files themselves must
        # define every reference outside the archive: one they do not is a
        # dependency on something else, which the plan does not name.
        provided = set()
        for path in libraries:
            provided |= {line for line in run(work, "llvm-nm", "--defined-only", "--extern-only",
                                              "--format=just-symbols", path).decode().splitlines()
                         if line and not line.endswith(":")}
        for obj in objects:
            refs = {line.split()[-1] for line in run(work, "llvm-nm", "--undefined-only", obj).decode().splitlines()}
            outside = sorted(r for r in refs if r not in own and r not in defined and r not in provided)
            require(not outside, f"{obj} depends on {', '.join(outside)}, which neither the library nor {stdlib} "
                                 "defines")
    support = set()
    if not stdlib:
        # SHD-15: a C++ product's inline code is walked as with a standard
        # library; nothing outside the archive is named for it.
        if cxx:
            for obj in objects:
                (units[obj]["calls"], units[obj]["outside"], _, units[obj]["std_code"],
                 units[obj]["inline"]) = classify(work, obj, units[obj]["symbols"], own)
        for obj in objects:
            refs = {line.split()[-1] for line in run(work, "llvm-nm", "--undefined-only", obj).decode().splitlines()}
            outside = sorted(r for r in refs if r not in own and r not in defined and r not in SUPPORT
                             and not r.startswith(SUPPORT_PREFIX))
            require(not outside, f"{obj} depends on {', '.join(outside)} outside the library: "
                                 "name the standard library in the plan")
            # SHD-17: what the compiler emits for the language (memcpy for
            # a struct copy, __divti3 for a 128-bit division) is the
            # client's link's to supply: named in the result and receipt.
            support |= {r for r in refs if r not in own and r not in defined}
    specs = [str((root / name).resolve(strict=True)) for name in plan.get("specification", [])]
    require(not set(specs).intersection(inputs), "linked source cannot be specification-only")
    result = dict(format=FORMAT, plan=str(plan_path), compiler=compiler, flags=flags, link=command, trace=[],
                  units=units, files=files, archives={}, unused=[], specification=specs,
                  external=[f"{', '.join(sorted(support))} (code the compiler emits for the language, "
                            "linked by the client)"] if support else [],
                  support=sorted(support), product="library", archive=archive)
    if std:
        result["std"] = std
    return result


def produce(plan_path, work, pork):
    plan = json.loads(plan_path.read_text())
    require(set(plan) <= {"sources", "defines", "specification", "archives", "language", "runtime", "stdlib",
                          "product", "includes", "archive"}, "unsupported build option")
    # SHD-17: a static archive as a product of its own, without a client.
    require(plan.get("product", "program") in ("program", "library"), "product is program or library")
    library = plan.get("product") == "library"
    # SHD-17: the archive's file name, which a client's receipt names: lib,
    # a name of letters, digits, _, - and +, and .a, so that it is no other
    # file of the product and links as -l<name>.
    require("archive" not in plan or (library and isinstance(plan["archive"], str)
                                      and re.fullmatch(r"lib[A-Za-z0-9_+-]+\.a", plan["archive"])),
            "archive names a library product's file: lib<name>.a")
    with_runtime = plan.get("runtime", False)
    require(isinstance(with_runtime, bool), "runtime is true or false")
    # One language per product: C (c11 or c23, not the GNU dialects) or C++23.
    language = plan.get("language", "c++23")
    require(language in ("c++23", "c11", "c23"), "unsupported language")
    cxx = language == "c++23"
    stdlib = plan.get("stdlib")
    require(stdlib in (None, "glibc", "libstdc++"), "unsupported standard library")
    require(stdlib != "libstdc++" or cxx, "libstdc++ needs a C++ product")
    require(not (stdlib and with_runtime), "pork's runtime and a standard library exclude each other")
    driver, suffix = ("clang++", ".cpp") if cxx else ("clang", ".c")
    root = plan_path.parent
    defines = plan.get("defines", [])
    require(isinstance(defines, list) and all(re.fullmatch(r"[A-Za-z]\w*(=-?\d+)?", d)
            and not d.startswith("PORK_") for d in defines), "unsupported macro")
    # The project's include directories, against the plan's directory: its
    # headers stay the project's (a system directory's would not be read).
    includes = plan.get("includes", [])
    require(isinstance(includes, list) and all(isinstance(d, str) and d for d in includes),
            "includes is a list of directories")
    include_dirs = [(root / d).resolve(strict=True) for d in includes]
    require(all(d.is_dir() for d in include_dirs), "an include is not a directory")
    require(len(set(include_dirs)) == len(include_dirs), "an include directory is named twice")
    # SHD-16: with a standard library the always-inliner runs, since the
    # library relies on always-inline functions it does not define.
    passes = [] if stdlib else ["-Xclang", "-disable-llvm-passes"]
    # SHD-2: clang emits the complete-object constructor and destructor (C1,
    # D1) as an alias at offset 0 of the base-object one (C2, D2), two names
    # for one section. Each is a function of its own here, in its own
    # section, as every other symbol of an object is.
    aliases = ["-Xclang", "-mno-constructor-aliases"] if cxx else []
    # SHD-16: C++ without a standard library is freestanding: no run-time
    # type information and no exceptions, whose support (libsupc++) is part
    # of the library. A dynamic_cast, typeid or throw then stops the build
    # with the compiler's reason.
    if cxx and not stdlib:
        aliases += ["-fno-rtti", "-fno-exceptions"]
    flags = ["--target=x86_64-unknown-linux-gnu", "-std=" + language, "-O0", "-fno-inline",
             *passes, *aliases, "-ffunction-sections", "-fno-lto", "-fno-stack-protector",
             "-I" + str(Path(__file__).resolve().parents[1] / "include"), *["-D" + d for d in defines],
             *["-I" + str(d) for d in include_dirs]]
    compiler = run(work, driver, "--version").decode().splitlines()[0]
    require("clang version 23." in compiler, "requires matching Clang 23")
    units = {}
    inputs = []
    files = {}

    def record(name):
        files[name] = digest((work / name).read_bytes())

    def compile_unit(source):
        path = (root / source).resolve(strict=True)
        require(path.suffix == suffix and str(path) not in inputs, f"invalid or duplicate input {path}")
        inputs.append(str(path))
        obj = f"unit{len(inputs)}.o"
        command = [driver, *flags, "-c", str(path), "-o", obj]
        run(work, *command)
        record(obj)
        # Bind header and macro changes even when machine code is unchanged.
        hashes = [digest(run(work, driver, *flags, *mode, "-E", str(path)))
                  for mode in ([], ["-DPORK_ANALYSIS"])]
        identity = digest(encode([compiler, command, hashes, files[obj], digest(path.read_bytes())]))
        units[obj] = dict(source=str(path), build=identity, command=command, symbols=symbols(work, obj, stdlib, cxx),
                          thunks=thunks(work, obj), interface=[], calls={}, outside={}, std_code={}, inline={})
        if stdlib or library:
            no_static_initialisation(work, obj)
        return obj

    require(isinstance(plan["sources"], list) and plan["sources"], "missing product sources")
    objects = [compile_unit(s) for s in plan["sources"]]
    if cxx and not stdlib and library:
        freestanding(work, objects)
    if library:
        require("archives" not in plan and not with_runtime, "a library product has no archives and no runtime")
        return library_product(work, plan_path, root, plan, compiler, flags, units, objects, files, inputs,
                               record, stdlib, cxx)
    archives = {}
    for i, sources in enumerate(plan.get("archives", [])):
        require(isinstance(sources, list) and sources, "empty archive")
        members = [compile_unit(s) for s in sources]
        name = f"lib{i}.a"
        run(work, "llvm-ar", "rcsD", name, *members)
        record(name)
        receipt = name + ".receipt"
        # Reproduce the export receipt, then analyze selected source bodies
        # together with the application. An export list omits private code.
        run(work, pork, "--no-config", "--jobs=1", "--color=never", "--no-warnings",
            "--receipt-library=" + name, "--receipt-out=" + receipt,
            *[units[m]["source"] for m in members], "--", *flags)
        record(receipt)
        archives[name] = members
    if cxx and not stdlib:
        freestanding(work, [*objects, *(m for members in archives.values() for m in members)])
    std = None
    if stdlib:
        startup = [library_file(work, name) for name in STARTUP]
        finish = [library_file(work, name) for name in FINISH]
        libraries = [library_file(work, name) for name in LIBRARIES[stdlib]]
        std = dict(library=stdlib, versions=library_versions(work, stdlib),
                   files={p: digest(Path(p).read_bytes()) for p in [*startup, *libraries, *finish]})
    else:
        run(work, "clang", "--target=x86_64-unknown-linux-gnu", "-x", "assembler", "-c", "-",
            "-o", "start.o", data=START)
        record("start.o")
    runtime = None
    fixed = startup if stdlib else ["start.o"]
    if with_runtime:
        command, prover, hashes, source, proof = runtime_unit(work, flags)
        record("runtime.o")
        build = digest(encode([compiler, command, prover, hashes, files["runtime.o"], source, proof]))
        runtime = dict(object="runtime.o", build=build, command=command, prover=prover, functions=RUNTIME,
                       not_stone=RUNTIME_NOT_STONE)
        fixed.append("runtime.o")
    link = ["ld.lld", "--threads=1", "--trace", "-e", "_start", "-o", "product", *fixed, *objects, *archives]
    if stdlib:
        link = ["ld.lld", "--threads=1", "-static", "--trace", "-Map=product.map", "-e", "_start", "-o", "product",
                *fixed, *objects, *archives, "--start-group", *libraries, "--end-group", *finish]
    try:
        trace = run(work, *link).decode().splitlines()
    except ValueError as error:
        missing = [n for n in RUNTIME if f"undefined symbol: {n}" in str(error)]
        if missing and not runtime:
            raise ValueError(f'{error}\n{", ".join(missing)}: add "runtime": true to the plan for pork\'s proved runtime')
        raise
    require(trace[:len(fixed) + len(objects)] == [*fixed, *objects], "unexpected linker contribution")
    possible = {f"{a}({m})": m for a, members in archives.items() for m in members}
    selected = trace[len(fixed) + len(objects):]
    if stdlib:
        # The library's members and the startup objects that close the link.
        std["members"] = [line for line in selected if line in finish or
                          any(line.startswith(lib + "(") and line.endswith(")") for lib in libraries)]
        selected = [line for line in selected if line not in std["members"]]
        require(all(f in trace for f in finish), "C library startup objects missing from the link")
    require(all(line in possible for line in selected) and len(set(selected)) == len(selected),
            "unknown archive contribution")
    objects.extend(possible[line] for line in selected)
    unused = sorted(set(units) - set(objects))
    units = {obj: units[obj] for obj in objects}
    if stdlib:
        # A call of another product function is no library call.
        own = {s for unit in units.values() for s in unit["symbols"]}
        implementation = set()
        for obj, unit in units.items():
            # The code in std's namespaces each function reaches: the analysis
            # tells the project's own (a specialization) from the library's.
            unit["calls"], unit["outside"], reached, unit["std_code"], unit["inline"] = classify(
                work, obj, unit["symbols"], own)
            implementation |= reached
        std["implementation"] = sorted(implementation)
    elif cxx:
        # SHD-15: without a standard library, a C++ product's inline code
        # is walked the same way; nothing is linked for it.
        own = {s for unit in units.values() for s in unit["symbols"]}
        for obj, unit in units.items():
            unit["calls"], unit["outside"], _, unit["std_code"], unit["inline"] = classify(
                work, obj, unit["symbols"], own)
    record("product")
    defined = {line.split()[0]: line.split()[1] for line in run(work, "llvm-nm", "--defined-only", "--format=posix",
                                                                "product").decode().splitlines()}
    if stdlib:
        # Every code section comes from the product's objects or the library;
        # every reference of the product's objects is defined in the result.
        record("product.map")
        sources = text_sections(work, "product.map")
        own = set(objects) | {f"{a}({m})" for a, members in archives.items() for m in members if m in objects}
        library = set(fixed) | set(std["members"])
        stray = sorted(s for s in sources - own - library if not s.startswith("<internal>"))
        require(not stray, f"unaccounted code from {', '.join(stray)}")
        for obj in objects:
            require(all(defined.get(s) in ("T", "t") for s in units[obj]["symbols"]),
                    f"linked function inventory differs from {obj}")
            refs = {line.split()[-1] for line in run(work, "llvm-nm", "--undefined-only", obj).decode().splitlines()}
            missing = sorted(r for r in refs if r not in defined)
            require(not missing, f"unresolved product symbols: {', '.join(missing)}")
    else:
        # Weak unresolved references can survive a successful static link.
        unresolved = run(work, "llvm-nm", "--undefined-only", "product").decode().strip()
        require(not unresolved, f"unresolved product symbols: {unresolved}")
        expected = ["_start"] + [s for obj in objects for s in units[obj]["symbols"]] + (sorted(RUNTIME) if runtime else [])
        actual = [name for name, kind in defined.items() if kind in ("T", "t")]
        require(sorted(actual) == sorted(expected), "linked function inventory differs from objects")
        # A weak definition is inline code the walk reached in an object.
        inline = {name for obj in objects for name in units[obj].get("inline", {})}
        weak = sorted(name for name, kind in defined.items() if kind == "W" and name not in inline)
        require(not weak, f"linked inline code no walk reached: {', '.join(weak)}")
    if runtime:
        check_runtime_calls(work)
    specs = [str((root / name).resolve(strict=True)) for name in plan.get("specification", [])]
    require(not set(specs).intersection(inputs), "linked source cannot be specification-only")
    result = dict(format=FORMAT, plan=str(plan_path), compiler=compiler, flags=flags, link=link, trace=trace,
                  units=units, files=files, archives=archives, unused=unused, specification=specs,
                  external=[STARTUP_NOTE if stdlib else "start.o (_start, Linux exit)"], product="program")
    if runtime:
        result["runtime"] = runtime
    if std:
        result["std"] = std
    return result


def verify(directory, pork):
    saved = json.loads((directory / "inventory.json").read_text())
    found = saved.get("format") if isinstance(saved, dict) else None
    require(found == FORMAT, f"built by another inventory format ({'none' if found is None else found}, "
                             f"this pork reads {FORMAT}): rebuild the directory")
    with tempfile.TemporaryDirectory() as tmp:
        current = produce(Path(saved["plan"]), Path(tmp), pork)
    require(current == saved, "build inputs, commands or inventory changed")
    for name, value in current["files"].items():
        require(digest((directory / name).read_bytes()) == value, f"changed delivery file {name}")
    return current


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--build", type=Path, help="build a new directory from this plan")
    parser.add_argument("--pork", type=Path, default=Path("build/pork"),
                        help="Pork binary for reproducing archive receipts")
    args = parser.parse_args()
    pork = args.pork.resolve()
    directory = args.directory.resolve()
    if args.build:
        directory.mkdir()
        result = produce(args.build.resolve(), directory, pork)
        (directory / "inventory.json").write_bytes(encode(result))
    else:
        print(encode(verify(directory, pork)).decode())


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
        sys.exit(f"Shield unavailable: {error}")
