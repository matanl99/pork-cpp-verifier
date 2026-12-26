#!/usr/bin/env python3
"""Silver over receipts (STN-228, docs/reference.md#receipts).

    check_receipt_silver.py <pork> <dir with divide.hpp, divide.cpp, app.cpp> <pork include dir>

The library divide.cpp is analysed with --silver and --receipt-out, and the
program app.cpp with --silver and --receipt, seeing only the header. The
receipt carries the C contract of each silver function, and the program's
proofs use it at the call: the precondition is checked there, the result
is arbitrary. It checks
  - the receipt has a contract for quotient and halve (silver), none for
    bump (stone, not silver),
  - by_zero breaks the precondition of quotient (not silver, error),
  - guarded keeps it (silver), halved has no precondition (silver),
  - the receipt has no contract for decrement (silver, its precondition
    calls another function),
  - bumped calls bump, which is stone but not silver in the receipt
    (callee), and decremented calls decrement, silver in the receipt but
    without a contract there (not supported),
  - the same verdicts with the library's sources, apart from what only the
    body shows,
  - in C, the same two reasons for functions with a pointer parameter, of
    which a receipt carries no contract (the call is declared without a
    prototype, so the proof reports the missing contract).
Exit 77 when cbmc is missing.
"""
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

LINE = re.compile(r"^.*?:\d+:\d+: (.+?): ((?:stone|not-stone|trusted|bronze|silver)\b.*)$")
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def run(pork, args, files, cwd, include):
    p = subprocess.run([pork, "--hints=no", "--color=never", "--silver", "--silver-jobs=2", "--no-silver-cache", *args,
                        *files, "--", "-std=c++23", "-I", str(cwd), "-I", include],
                       capture_output=True, text=True, cwd=cwd)
    verdicts = {}
    for line in p.stdout.splitlines():
        m = LINE.match(line)
        if m:
            verdicts[m.group(1)] = m.group(2)
    return p, verdicts


def expect(verdicts, name, start, contains=""):
    v = verdicts.get(name)
    check(v is not None and v.startswith(start) and contains in v,
          f"{name}: expected '{start}' with '{contains}', got {v!r}")


C_HEADER = "void add_to(unsigned *t, int a, int b);\nvoid put_one(unsigned *t);\n"
C_LIBRARY = ('#include "ptr.h"\nvoid add_to(unsigned *t, int a, int b) { *t = (unsigned)(a + b); }\n'
             "void put_one(unsigned *t) { *t = 1u; }\n")
C_APP = ('#include "ptr.h"\nvoid put_sum(unsigned *t) { add_to(t, 1, 2); }\n'
         "void put_first(unsigned *t) { put_one(t); }\n")


def c_receipt_reasons(pork, d, include):
    d.mkdir()
    (d / "ptr.h").write_text(C_HEADER)
    (d / "ptr.c").write_text(C_LIBRARY)
    (d / "app.c").write_text(C_APP)
    subprocess.run([shutil.which("cc") or "clang", "-std=c11", "-c", "ptr.c", "-o", "ptr.o"], cwd=d, check=True,
                   timeout=60)
    subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", "libptr.a", "ptr.o"], cwd=d, check=True, timeout=60)
    common = [pork, "--hints=no", "--color=never", "--silver", "--silver-jobs=2", "--no-silver-cache"]
    tail = ["--", "-std=c11", "-I", str(d)]
    p = subprocess.run([*common, f"--receipt-out={d / 'libptr.receipt'}", f"--receipt-library={d / 'libptr.a'}",
                        "--receipt-header=ptr.h", "ptr.c", *tail], capture_output=True, text=True, cwd=d)
    check(p.returncode in (0, 1) and (d / "libptr.receipt").exists(), f"C --receipt-out: {p.stdout}{p.stderr}")
    p = subprocess.run([*common, f"--receipt={d / 'libptr.receipt'}", "app.c", *tail], capture_output=True,
                       text=True, cwd=d)
    v = {}
    for line in p.stdout.splitlines():
        m = LINE.match(line)
        if m:
            v[m.group(1)] = m.group(2)
    expect(v, "put_sum", "stone: not silver (callee): calls 'add_to', which is stone but not silver in the receipt "
                         "of libptr.a")
    expect(v, "put_first", "stone: not silver (not supported): calls 'put_one', silver in the receipt of libptr.a, "
                           "but the receipt carries no contract for it")


def two_directories(pork, d, src, include):
    """The same library built from the same sources in two directories gives
    the same receipt: a contract's `#line` names the source relative to the
    receipt, never the directory it was built in."""
    receipts = []
    for name in ["one", "two"]:
        root = d / name
        (root / "src").mkdir(parents=True)
        (root / "build").mkdir()
        for f in ["divide.hpp", "divide.cpp"]:
            shutil.copy(src / f, root / "src" / f)
        cxx = shutil.which("clang++") or "c++"
        subprocess.run([cxx, "-std=c++23", "-I", "src", "-I", include, "-c", "src/divide.cpp", "-o",
                        "build/divide.o"], cwd=root, check=True, timeout=60)
        subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", "build/libdivide.a", "build/divide.o"], cwd=root,
                       check=True, timeout=60)
        p = subprocess.run([pork, "--hints=no", "--color=never", "--silver", "--silver-jobs=2", "--no-silver-cache",
                            "--receipt-out=build/libdivide.receipt", "--receipt-library=build/libdivide.a",
                            "src/divide.cpp", "--", "-std=c++23", "-I", "src", "-I", include],
                           capture_output=True, text=True, cwd=root)
        receipt = root / "build" / "libdivide.receipt"
        check(p.returncode == 0 and receipt.exists(), f"{name}: --receipt-out: exit {p.returncode}: {p.stderr}")
        receipts.append(receipt.read_text() if receipt.exists() else "")
    lines = [line for line in receipts[0].splitlines() if line.startswith("  c #line ")]
    check(lines and all('"../src/divide.cpp"' in line for line in lines),
          f"receipt: #line not relative to the receipt: {lines[:2]}")
    check(str(d) not in receipts[0], "receipt: shows the directory it was built in")
    check(receipts[0] == receipts[1], "receipts of the same library built in two directories differ")


def main():
    if shutil.which("cbmc") is None:
        print("receipt_silver: SKIP (no cbmc)")
        return 77
    pork, src, include = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]), str(Path(sys.argv[3]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        for f in ["divide.hpp", "divide.cpp", "app.cpp"]:
            shutil.copy(src / f, d / f)
        lib = d / "libdivide.a"
        cxx = shutil.which("clang++") or "c++"
        subprocess.run([cxx, "-std=c++23", "-I", str(d), "-I", include, "-c", "divide.cpp", "-o", "divide.o"],
                       cwd=d, check=True, timeout=60)
        subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", str(lib), "divide.o"], cwd=d, check=True, timeout=60)
        receipt = d / "libdivide.receipt"

        extra = [d / "first file.c", d / "second.c"]
        for path in extra:
            path.write_text(f"/* {path.name} */\n")
        args = [f"--receipt-out={receipt}", f"--receipt-library={lib}", *(f"--contracts={f}" for f in extra)]
        p, v = run(pork, args, ["divide.cpp"], d, include)
        check(p.returncode == 0 and receipt.exists(), f"--receipt-out: exit {p.returncode}: {p.stderr}")
        expect(v, "divide::quotient", "silver")
        expect(v, "divide::halve", "silver")
        expect(v, "divide::bump", "stone: not silver")
        expect(v, "divide::decrement", "silver")
        text = receipt.read_text() if receipt.exists() else ""
        std = Path(include).parent / "contracts" / "std.c"
        expected = [f"# contract {f.name} sha256 {hashlib.sha256(f.read_bytes()).hexdigest()}"
                    for f in [std, *extra]]
        hashes = [line for line in text.splitlines() if line.startswith("# contract ")]
        check(hashes == expected, f"receipt: expected {expected}, got {hashes}")
        for path in extra:
            path.unlink()
        entries = {}
        for block in re.split(r"^function ", text, flags=re.M)[1:]:
            entries[re.search(r"^  name (.*)$", block, re.M).group(1)] = block
        check("\n  c #define f_divide__quotient_" in entries.get("divide::quotient", "")
              and "precondition of 'divide::quotient'" in entries.get("divide::quotient", ""),
              "receipt: no contract for divide::quotient")
        check("\n  c " in entries.get("divide::halve", ""), "receipt: no contract for divide::halve")
        check("\n  c " not in entries.get("divide::bump", ""), "receipt: a contract for divide::bump, not silver")
        check("\n  c " not in entries.get("divide::decrement", ""),
              "receipt: a contract for divide::decrement, whose precondition calls a function")

        p, v = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d, include)
        check(p.returncode in (0, 1), f"app.cpp with the receipt: exit {p.returncode}: {p.stderr}")
        expect(v, "by_zero", "stone: not silver (error): precondition of 'divide::quotient'")
        expect(v, "guarded", "silver: assuming receipt libdivide.a")
        expect(v, "halved", "silver: assuming receipt libdivide.a")
        expect(v, "bumped", "stone: not silver (callee): calls 'divide::bump', which is stone but not silver "
                            "in the receipt of libdivide.a")
        expect(v, "decremented", "stone: not silver (not supported): calls 'divide::decrement', silver in the "
                                 "receipt of libdivide.a, but the receipt carries no contract for it")

        # Receipts written before contract hashes carry the same verdicts.
        receipt.write_text(re.sub(r"^# contract .*\n", "", text, flags=re.M))
        old, legacy = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d, include)
        check(old.returncode == p.returncode and legacy == v, f"legacy receipt: {legacy}, {old.stderr}")

        p, w = run(pork, [], ["divide.cpp", "app.cpp"], d, include)
        for name in ["by_zero", "guarded", "halved"]:
            level = lambda x: (x or "").split(":")[0] + (" error" if "(error)" in (x or "") else "")
            check(level(w.get(name)) == level(v.get(name)),
                  f"{name}: with the sources {w.get(name)!r}, with the receipt {v.get(name)!r}")

        c_receipt_reasons(pork, d / "c", include)
        two_directories(pork, d / "two", src, include)

    for f in failures:
        print("FAIL " + f)
    print("receipt_silver: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
