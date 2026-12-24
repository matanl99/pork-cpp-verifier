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


def produce(plan_path, work, pork):
    plan = json.loads(plan_path.read_text())
    require(set(plan) <= {"sources", "defines", "specification", "archives", "language", "runtime"},
            "unsupported build option")
    with_runtime = plan.get("runtime", False)
    require(isinstance(with_runtime, bool), "runtime is true or false")
    # One language per product: C (c11 or c23, not the GNU dialects) or C++23.
    language = plan.get("language", "c++23")
    require(language in ("c++23", "c11", "c23"), "unsupported language")
    cxx = language == "c++23"
    driver, suffix = ("clang++", ".cpp") if cxx else ("clang", ".c")
    root = plan_path.parent
    defines = plan.get("defines", [])
    require(isinstance(defines, list) and all(re.fullmatch(r"[A-Za-z]\w*(=-?\d+)?", d)
            and not d.startswith("PORK_") for d in defines), "unsupported macro")
    flags = ["--target=x86_64-unknown-linux-gnu", "-std=" + language, "-O0", "-fno-inline",
             "-Xclang", "-disable-llvm-passes", "-ffunction-sections", "-fno-lto", "-fno-stack-protector",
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
    run(work, "clang", "--target=x86_64-unknown-linux-gnu", "-x", "assembler", "-c", "-",
        "-o", "start.o", data=START)
    record("start.o")
    runtime = None
    fixed = ["start.o"]
    if with_runtime:
        command, prover, hashes, source, proof = runtime_unit(work, flags)
        record("runtime.o")
        build = digest(encode([compiler, command, prover, hashes, files["runtime.o"], source, proof]))
        runtime = dict(object="runtime.o", build=build, command=command, prover=prover, functions=RUNTIME,
                       not_stone=RUNTIME_NOT_STONE)
        fixed.append("runtime.o")
    link = ["ld.lld", "--threads=1", "--trace", "-e", "_start", "-o", "product", *fixed, *objects, *archives]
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
    require(all(line in possible for line in selected) and len(set(selected)) == len(selected),
            "unknown archive contribution")
    objects.extend(possible[line] for line in selected)
    unused = sorted(set(units) - set(objects))
    units = {obj: units[obj] for obj in objects}
    record("product")
    # Weak unresolved references can survive a successful static link.
    unresolved = run(work, "llvm-nm", "--undefined-only", "product").decode().strip()
    require(not unresolved, f"unresolved product symbols: {unresolved}")
    expected = ["_start"] + [s for obj in objects for s in units[obj]["symbols"]] + (sorted(RUNTIME) if runtime else [])
    actual = [line.split()[0] for line in run(work, "llvm-nm", "--defined-only", "--format=posix",
                                             "product").decode().splitlines() if line.split()[1] in ("T", "t", "W")]
    require(sorted(actual) == sorted(expected), "linked function inventory differs from objects")
    if runtime:
        check_runtime_calls(work)
    specs = [str((root / name).resolve(strict=True)) for name in plan.get("specification", [])]
    require(not set(specs).intersection(inputs), "linked source cannot be specification-only")
    result = dict(plan=str(plan_path), compiler=compiler, flags=flags, link=link, trace=trace, units=units,
                  files=files, archives=archives, unused=unused, specification=specs,
                  external=["start.o (_start, Linux exit)"])
    if runtime:
        result["runtime"] = runtime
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
