#!/usr/bin/env python3
"""Receipts in a CMake build (STN-228, cmake/Pork.cmake).

    check_cmake_receipt.py <pork> <tests/cmake_receipt> <pork's cmake dir>

The app fetches the library `clear` with FetchContent (a local source) and
links it; the library calls pork_receipt, the app pork_analyse. In two build
directories with different compiler flags, from empty, with parallel jobs:
  - building app_pork writes the receipt next to libclear.a first, and its
    SHA-256 is the one of that build's library file (the two differ),
  - the app's report: the call with a separate integer is Stone with the
    receipt, the one with an element of the vector it clears is rejected,
  - after a change of the library function (now not Stone) the next build
    of app_pork gives each configuration the new verdict,
  - a library file changed after its receipt was written, and a missing
    receipt, are errors when the app is analysed (exit 2).
Exit 77 when cmake or ninja is missing.
"""
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def sh(args, cwd):
    return subprocess.run(args, capture_output=True, text=True, cwd=cwd)


def verdict(report, name):
    m = re.search(r"^.*?:\d+:\d+: " + re.escape(name) + r": (.*)$", report, re.M)
    return m.group(1) if m else None


def main():
    if shutil.which("cmake") is None or shutil.which("ninja") is None:
        print("cmake_receipt: SKIP (no cmake or ninja)")
        return 77
    pork, src, cmake_dir = (str(Path(a).resolve()) for a in sys.argv[1:4])
    configs = {"release": ["-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_FLAGS=-O2"],
               "debug": ["-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_CXX_FLAGS=-O0 -DCLEAR_CHECKED=1"]}
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        shutil.copytree(Path(src) / "clear", d / "clear")
        shutil.copytree(Path(src) / "app", d / "app")
        hashes = {}
        for name, flags in configs.items():
            b = d / f"build-{name}"
            p = sh(["cmake", "-S", "app", "-B", str(b), "-G", "Ninja", *flags, f"-DCMAKE_MODULE_PATH={cmake_dir}",
                    f"-DPORK_EXECUTABLE={pork}", f"-DCLEAR_SOURCE_DIR={d / 'clear'}"], d)
            check(p.returncode == 0, f"{name}: configure: {p.stdout}{p.stderr}")
            p = sh(["cmake", "--build", str(b), "--target", "app_pork", "-j4"], d)
            check(p.returncode == 0, f"{name}: build app_pork: {p.stdout}{p.stderr}")
            lib = b / "_deps" / "clear-build" / "libclear.a"
            receipt = b / "_deps" / "clear-build" / "libclear.receipt"
            check(lib.exists() and receipt.exists(), f"{name}: no libclear.a or libclear.receipt")
            if not (lib.exists() and receipt.exists()):
                continue
            sha = hashlib.sha256(lib.read_bytes()).hexdigest()
            hashes[name] = sha
            check(f"\nlibrary libclear.a sha256 {sha}\n" in receipt.read_text(),
                  f"{name}: the receipt is not for this build's library file")
            check(re.search(r"^header .*clear\.hpp sha256 [0-9a-f]{64}$", receipt.read_text(), re.M) is not None,
                  f"{name}: the receipt names no header")
            report = (b / "app.pork.txt").read_text() if (b / "app.pork.txt").exists() else ""
            v = verdict(report, "separate") or ""
            check(v.startswith("stone") and "receipt libclear.a" in v, f"{name}: separate: {v!r}")
            v = verdict(report, "overlapping") or ""
            check(v.startswith("not-stone: loans: operands 'v' and 'v[*]' of the call to 'clear::clear_and_read'"),
                  f"{name}: overlapping: {v!r}")
        check(len(set(hashes.values())) == len(configs), f"the two builds have the same library file: {hashes}")

        # The library function changes: a static counter makes it not Stone.
        cpp = d / "clear" / "src" / "clear.cpp"
        cpp.write_text(cpp.read_text().replace("  v.clear();", "  static int calls = 0;\n  calls = calls + 1;\n  v.clear();"))
        for name in configs:
            b = d / f"build-{name}"
            p = sh(["cmake", "--build", str(b), "--target", "app_pork", "-j4"], d)
            check(p.returncode == 0, f"{name}: rebuild app_pork: {p.stdout}{p.stderr}")
            report = (b / "app.pork.txt").read_text() if (b / "app.pork.txt").exists() else ""
            v = verdict(report, "separate") or ""
            check(v.startswith("not-stone: calls 'clear::clear_and_read', which the receipt of libclear.a gives "
                               "not-stone"), f"{name}: separate after the change: {v!r}")

        # A library file changed after its receipt, and a missing receipt.
        b = d / "build-release"
        lib = b / "_deps" / "clear-build" / "libclear.a"
        receipt = b / "_deps" / "clear-build" / "libclear.receipt"
        args = [pork, "--color=never", f"--receipt={receipt}", "-p", str(b), str(d / "app" / "main.cpp")]
        with open(lib, "ab") as f:
            f.write(b"\n")
        p = sh(args, d)
        check(p.returncode == 2 and "its SHA-256 differs" in p.stderr, f"stale receipt: exit {p.returncode}: {p.stderr}")
        receipt.unlink()
        p = sh(args, d)
        check(p.returncode == 2 and "cannot read the file" in p.stderr, f"missing receipt: exit {p.returncode}: {p.stderr}")

    for f in failures:
        print("FAIL " + f)
    print("cmake_receipt: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
