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


def symbols(work, obj):
    code = {}
    for line in run(work, "llvm-nm", "--defined-only", "--format=posix", obj).decode().splitlines():
        name, kind, offset, size = line.split()
        if kind in "Tt":
            require(name not in code and int(offset, 16) == 0, f"ambiguous symbol {name}")
            code[name] = int(size, 16)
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
    return sorted(code)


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


def external_calls(work, obj):
    """Per function of the object, the functions its code refers to that the
    object does not define (the relocations of its .text.<name> section)."""
    local = {line.split()[0] for line in
             run(work, "llvm-nm", "--defined-only", "--format=posix", obj).decode().splitlines()}
    calls, section = {}, None
    for line in run(work, "llvm-objdump", "-r", obj).decode().splitlines():
        if m := re.match(r"RELOCATION RECORDS FOR \[\.text\.(\S+)\]:", line):
            section = calls.setdefault(m.group(1), set())
        elif line.startswith("RELOCATION RECORDS"):
            section = None
        elif section is not None and (m := re.match(r"[0-9a-f]+\s+\S+\s+(\S+?)(?:[+-]0x[0-9a-f]+)?$", line)):
            if not m.group(1).startswith(".") and m.group(1) not in local:
                section.add(m.group(1))
    return {name: sorted(targets) for name, targets in sorted(calls.items()) if targets}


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


def produce(plan_path, work, pork):
    plan = json.loads(plan_path.read_text())
    require(set(plan) <= {"sources", "defines", "specification", "archives", "language", "runtime", "stdlib"},
            "unsupported build option")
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
    # SHD-16: with a standard library the always-inliner runs, since the
    # library relies on always-inline functions it does not define.
    passes = [] if stdlib else ["-Xclang", "-disable-llvm-passes"]
    flags = ["--target=x86_64-unknown-linux-gnu", "-std=" + language, "-O0", "-fno-inline",
             *passes, "-ffunction-sections", "-fno-lto", "-fno-stack-protector",
             "-I" + str(Path(__file__).resolve().parents[1] / "include"), *["-D" + d for d in defines]]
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
        units[obj] = dict(source=str(path), build=identity, command=command, symbols=symbols(work, obj))
        if stdlib:
            no_static_initialisation(work, obj)
            units[obj]["calls"] = external_calls(work, obj)
        return obj

    require(isinstance(plan["sources"], list) and plan["sources"], "missing product sources")
    objects = [compile_unit(s) for s in plan["sources"]]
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
        for unit in units.values():
            unit["calls"] = {f: kept for f, targets in unit["calls"].items()
                             if (kept := [t for t in targets if t not in own])}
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
        actual = [name for name, kind in defined.items() if kind in ("T", "t", "W")]
        require(sorted(actual) == sorted(expected), "linked function inventory differs from objects")
    if runtime:
        check_runtime_calls(work)
    specs = [str((root / name).resolve(strict=True)) for name in plan.get("specification", [])]
    require(not set(specs).intersection(inputs), "linked source cannot be specification-only")
    result = dict(plan=str(plan_path), compiler=compiler, flags=flags, link=link, trace=trace, units=units,
                  files=files, archives=archives, unused=unused, specification=specs,
                  external=[STARTUP_NOTE if stdlib else "start.o (_start, Linux exit)"])
    if runtime:
        result["runtime"] = runtime
    if std:
        result["std"] = std
    return result


def verify(directory, pork):
    saved = json.loads((directory / "inventory.json").read_text())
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
