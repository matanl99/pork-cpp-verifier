"""Build or reproduce a small, closed x86-64 Linux delivery for Shield."""
import argparse
import collections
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
FORMAT = 4


# SHD-15: the implementation namespaces of the standard library (std,
# __gnu_cxx, __cxxabiv1), by the Itanium name, also for local entities of
# their functions (_ZZ).
STD = re.compile(r"_ZZ?(St|N[rVKRO]*St|N[rVKRO]*9__gnu_cxx|N[rVKRO]*10__cxxabiv1|9__gnu_cxx)")


Symbol = collections.namedtuple("Symbol", "name letter extern defined value size")
_TABLES = {}


def symbol_table(work, path):
    """SHD-2: the symbols of an object, an archive or the linked product,
    from one llvm-readobj pass, per archive member (a plain file under
    None). Each symbol has its llvm-nm letter where the builder reads one
    (T, t, W, V, i, u, U, w, v; another defined symbol has ? or ?l),
    whether it is global, whether it is defined, its value and its size.
    Read once per file: the files do not change after they are made."""
    key = str((Path(work) / path).resolve())
    if key in _TABLES:
        return _TABLES[key]
    tables = {}
    for f in json.loads(run(work, "llvm-readobj", "--elf-output-style=JSON", "--sections", "--symbols", path)):
        file = f["FileSummary"]["File"]
        member = file[file.index("(") + 1:-1] if file.endswith(")") and "(" in file else None
        executable = {s["Section"]["Name"]["Name"] for s in f.get("Sections", [])
                      if any(flag["Name"] == "SHF_EXECINSTR" for flag in s["Section"]["Flags"]["Flags"])}
        table = tables.setdefault(member, [])
        for entry in f.get("Symbols", []):
            sym = entry["Symbol"]
            name, kind, binding = sym["Name"]["Name"], sym["Type"]["Name"], sym["Binding"]["Name"]
            section = sym["Section"]["Name"]
            if not name or kind in ("Section", "File"):
                continue
            defined = section != "Undefined"
            if not defined:
                letter = ("v" if kind == "Object" else "w") if binding == "Weak" else "U"
            elif kind == "GNU_IFunc":
                letter = "i"
            elif binding == "Weak":
                letter = "V" if kind == "Object" else "W"
            elif binding == "Unique":
                letter = "u"
            elif section in executable:
                letter = "T" if binding == "Global" else "t"
            else:
                letter = "?" if binding == "Global" else "?l"
            table.append(Symbol(name, letter, binding != "Local", defined, sym["Value"], sym["Size"]))
    _TABLES[key] = tables
    return tables


def write_symbols(work, objects, units, providers, record):
    """SHD-2: the product's symbol table, symbols.json in the delivery, for
    a reader to see why a name counted as the library's: each global name
    a product object defines or refers to, with the objects that define
    it, those that refer to it, whether a library exports it, and what
    outside the product's objects provides it (providers: each a label,
    such as a named library's file, with the names it defines)."""
    table = {}
    for obj in objects:
        for s in symbol_table(work, obj).get(None, []):
            if s.defined and not s.extern:
                continue
            entry = table.setdefault(s.name, dict(defined_in=[], referenced_by=[], exported=False, provided_by=[]))
            (entry["defined_in"] if s.defined else entry["referenced_by"]).append(obj)
            entry["exported"] = entry["exported"] or s.name in units[obj].get("interface", [])
    for label, names in providers:
        for name in names & table.keys():
            table[name]["provided_by"].append(label)
    (Path(work) / "symbols.json").write_bytes(encode(dict(symbols=table)))
    record("symbols.json")


def library_defines(work, path):
    """The global symbols a named library's archive defines, from one
    llvm-nm pass (its binding, not the case of its letter: an ifunc such
    as strlen prints as i). Read once per archive."""
    key = ("library", path)
    if key not in _TABLES:
        _TABLES[key] = {line for line in run(work, "llvm-nm", "--defined-only", "--extern-only", "--format=just-symbols",
                                             path).decode().splitlines() if line and not line.endswith(":")}
    return _TABLES[key]


def undefined_refs(work, path):
    """The names a file refers to and does not define."""
    return {s.name for s in symbol_table(work, path).get(None, []) if not s.defined}


def symbols(work, obj, stdlib=False, weak=False):
    """The product functions of an object. With a standard library, the
    instances of std templates and inline functions are code of the object
    too, but no product functions (SHD-15). So are a C++ product's inline
    functions without one (weak): the walk in core (core/ShieldClasses.cpp)
    accounts for them."""
    code, product = {}, []
    for name, kind, _, defined, offset, size in symbol_table(work, obj).get(None, []):
        if defined and (kind in ("T", "t") or ((stdlib or weak) and kind == "W")):
            require(name not in code and offset == 0, f"ambiguous symbol {name}")
            code[name] = size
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
    # SHD-7: __assert_fail itself traps and cannot return. Its own
    # instructions are followed from its entry: every path reaches a ud2
    # before a ret, a jump out of it or its end. A ud2 elsewhere (after
    # unreachable code in memset) proves nothing, and a ret behind the ud2
    # (the epilogue -O0 still writes) is never reached.
    block = re.search(r"^[0-9a-f]+ <__assert_fail>:\n(.*?)(?=^[0-9a-f]+ <|\Z)", text, re.M | re.S)
    require(block is not None, "pork runtime __assert_fail missing from the product")
    code = {}
    for m in re.finditer(r"^\s*([0-9a-f]+):\s+(\S+)(.*)$", block.group(1), re.M):
        target = re.match(r"\s*(?:0x)?([0-9a-f]+)\s+<([^>+]+)", m.group(3))
        code[int(m.group(1), 16)] = (m.group(2), target)
    addresses = sorted(code)
    require(addresses, "pork runtime __assert_fail has no instructions")
    following = dict(zip(addresses, addresses[1:]))
    seen, todo, trapped = set(), [addresses[0]], False
    while todo:
        at = todo.pop()
        if at in seen:
            continue
        seen.add(at)
        mnemonic, target = code[at]
        if mnemonic == "ud2":
            trapped = True
            continue
        require(not mnemonic.startswith("ret"), "pork runtime __assert_fail can return")
        nexts = []
        # A branch is a jump (indirect ones too) or any instruction with a
        # direct target (loop, jrcxz, xbegin): its target is followed.
        if mnemonic.startswith("j") or target is not None:
            require(target is not None and target.group(2) == "__assert_fail" and int(target.group(1), 16) in code,
                    "pork runtime __assert_fail jumps out of itself")
            nexts.append(int(target.group(1), 16))
        if mnemonic not in ("jmp", "jmpq"):
            require(at in following, "pork runtime __assert_fail runs past its end")
            nexts.append(following[at])
        todo.extend(nexts)
    require(trapped, "pork runtime __assert_fail does not trap")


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
    defined = {s.name for obj in objects for s in symbol_table(work, obj).get(None, []) if s.defined and s.extern}
    for obj in objects:
        support = sorted(r for r in undefined_refs(work, obj) if r.startswith(CXX_SUPPORT) and r not in defined)
        require(not support, f"{obj} refers to the C++ support library ({', '.join(support)}), which a product "
                             "without a standard library does not have: define them in the product's sources, "
                             "or name the standard library in the plan")


def code_graph(work, obj):
    """SHD-15: the facts the classes of an object's code are drawn from
    (core/ShieldClasses.cpp): its defined symbols, each with its section
    and whether it is code, and per section what its relocations refer
    to (a symbol, or a section's name for a local symbol or unnamed
    data)."""
    defined = {}
    for line in run(work, "llvm-objdump", "-t", obj).decode().splitlines():
        m = re.match(r"^[0-9a-f]{16} (.{7}) (\S+)\t[0-9a-f]+ (?:\.hidden )?(\S+)$", line)
        if not m or m.group(2) == "*UND*" or m.group(1)[6] in "df":
            continue
        flags, section, name = m.groups()
        defined[name] = dict(section=section, code=flags[6] == "F")
    edges, current = {}, None
    for line in run(work, "llvm-objdump", "-r", obj).decode().splitlines():
        if m := re.match(r"RELOCATION RECORDS FOR \[(\S+)\]:", line):
            current = edges.setdefault(m.group(1), set())
        elif current is not None and (m := re.match(r"[0-9a-f]+\s+\S+\s+(\S+?)(?:[+-]0x[0-9a-f]+)?$", line)):
            current.add(m.group(1))
    return dict(symbols=defined, relocations={section: sorted(names) for section, names in edges.items()})


THUNK = re.compile(r"_ZT(h|v)(n?\d+_)(n?\d+_)?(.+)$")


def thunks(work, obj, graph):
    """SHD-15: the this-adjusting thunks of the object (a class with two
    bases that have virtual functions), each with the function it
    forwards to. A thunk counts as part of that function when its machine
    code does nothing else: it only moves values between registers and
    the stack frame, adjusts registers by constants or through a load
    (the offset a virtual thunk reads from the table), and ends in a jump
    to the function its name gives, the one relocation of its section.
    Anything else, such as a call or a store outside the frame, leaves it
    a gap. A covariant thunk (_ZTc) adjusts the result after a call and
    is never one. graph: the object's code graph (code_graph)."""
    edges = graph["relocations"]
    out = {}
    for name, symbol in graph["symbols"].items():
        m = THUNK.match(name)
        if not symbol["code"] or not m or (m.group(1) == "h" and m.group(3)):
            continue
        target = "_Z" + m.group(4)
        section = symbol["section"]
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
              and relocations == [target + "-0x4"] and edges.get(section, []) == [target])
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


def library_product(work, plan_path, root, plan, compiler, flags, units, objects, files, record, stdlib, cxx,
                    specification):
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
    defined = {s.name for obj in objects for s in symbol_table(work, obj).get(None, []) if s.defined}
    interface = {}
    for obj in objects:
        exported = sorted(s.name for s in symbol_table(work, obj).get(None, [])
                          if s.defined and s.extern and s.letter == "T" and s.name in units[obj]["symbols"])
        for name in exported:
            require(name not in interface, f"{name} is defined in more than one member")
            interface[name] = obj
        units[obj]["interface"] = sorted(exported)
    std = None
    if stdlib:
        libraries = [library_file(work, name) for name in LIBRARIES[stdlib]]
        std = dict(library=stdlib, versions=library_versions(work, stdlib),
                   files={p: digest(Path(p).read_bytes()) for p in libraries}, members=[])
        # Nothing is linked, so the named library's files themselves must
        # define every reference outside the archive: one they do not is a
        # dependency on something else, which the plan does not name.
        provided = {name for path in libraries for name in library_defines(work, path)}
        for obj in objects:
            refs = undefined_refs(work, obj)
            outside = sorted(r for r in refs if r not in own and r not in defined and r not in provided)
            require(not outside, f"{obj} depends on {', '.join(outside)}, which neither the library nor {stdlib} "
                                 "defines")
    support = set()
    if not stdlib:
        # SHD-15: a C++ product's inline code is walked in core as with a
        # standard library; nothing outside the archive is named for it.
        for obj in objects:
            refs = undefined_refs(work, obj)
            outside = sorted(r for r in refs if r not in own and r not in defined and r not in SUPPORT
                             and not r.startswith(SUPPORT_PREFIX))
            require(not outside, f"{obj} depends on {', '.join(outside)} outside the library: "
                                 "name the standard library in the plan")
            # SHD-17: what the compiler emits for the language (memcpy for
            # a struct copy, __divti3 for a 128-bit division) is the
            # client's link's to supply: named in the result and receipt.
            support |= {r for r in refs if r not in own and r not in defined}
    specs = specification()
    write_symbols(work, objects, units, [(Path(p).name, library_defines(work, p)) for p in libraries] if stdlib else [],
                  record)
    result = dict(format=FORMAT, plan=str(plan_path), compiler=compiler, flags=flags, link=command, trace=[],
                  units=units, files=files, archives={}, unused=[], specification=specs,
                  external=[f"{', '.join(sorted(support))} (code the compiler emits for the language, "
                            "linked by the client)"] if support else [],
                  support=sorted(support), product="library", archive=archive)
    if std:
        result["std"] = std
    return result


def produce(plan_path, work, pork):
    _TABLES.clear()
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
        graph = code_graph(work, obj)
        units[obj] = dict(source=str(path), build=identity, command=command, symbols=symbols(work, obj, stdlib, cxx),
                          interface=[], graph=graph, thunks=thunks(work, obj, graph))
        if stdlib or library:
            no_static_initialisation(work, obj)
        return obj

    # The sources only a specification uses (a Diamond reference): not
    # linked, but analysed with the product, so their text is bound as a
    # unit's is, by its source and preprocessed text (SHD-3).
    def specification():
        out = {}
        for name in plan.get("specification", []):
            path = (root / name).resolve(strict=True)
            require(str(path) not in inputs, "linked source cannot be specification-only")
            require(path.suffix == suffix and str(path) not in out, f"invalid or duplicate specification {path}")
            hashes = [digest(run(work, driver, *flags, *mode, "-E", str(path)))
                      for mode in ([], ["-DPORK_ANALYSIS"])]
            out[str(path)] = digest(encode([compiler, flags, hashes, digest(path.read_bytes())]))
        return out

    require(isinstance(plan["sources"], list) and plan["sources"], "missing product sources")
    objects = [compile_unit(s) for s in plan["sources"]]
    if cxx and not stdlib and library:
        freestanding(work, objects)
    if library:
        require("archives" not in plan and not with_runtime, "a library product has no archives and no runtime")
        return library_product(work, plan_path, root, plan, compiler, flags, units, objects, files, record,
                               stdlib, cxx, specification)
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
    record("product")
    defined = {s.name: s.letter for s in symbol_table(work, "product").get(None, []) if s.defined}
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
            missing = sorted(r for r in undefined_refs(work, obj) if r not in defined)
            require(not missing, f"unresolved product symbols: {', '.join(missing)}")
    else:
        # Weak unresolved references can survive a successful static link.
        unresolved = sorted(undefined_refs(work, "product"))
        require(not unresolved, f"unresolved product symbols: {', '.join(unresolved)}")
        expected = ["_start"] + [s for obj in objects for s in units[obj]["symbols"]] + (sorted(RUNTIME) if runtime else [])
        actual = [name for name, kind in defined.items() if kind in ("T", "t")]
        require(sorted(actual) == sorted(expected), "linked function inventory differs from objects")
        # A weak definition is inline code: Pork checks that the walk of an
        # object reached it (core/ShieldClasses.cpp).
        linked_weak = sorted(name for name, kind in defined.items() if kind == "W")
    if runtime:
        check_runtime_calls(work)
    specs = specification()
    # What provides the names the product's objects do not define: the
    # named library, or the minimal startup, and pork's runtime.
    providers = [(Path(p).name, library_defines(work, p)) for p in libraries] if stdlib else []
    for obj in ([] if stdlib else ["start.o"]) + (["runtime.o"] if runtime else []):
        providers.append((obj, {s.name for s in symbol_table(work, obj).get(None, []) if s.defined and s.extern}))
    write_symbols(work, objects, units, providers, record)
    result = dict(format=FORMAT, plan=str(plan_path), compiler=compiler, flags=flags, link=link, trace=trace,
                  units=units, files=files, archives=archives, unused=unused, specification=specs,
                  external=[STARTUP_NOTE if stdlib else "start.o (_start, Linux exit)"], product="program",
                  linked_weak=[] if stdlib else linked_weak)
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
        # The reason alone: pork's Shield line adds its prefix (core/Levels.hpp).
        sys.exit(str(error))
