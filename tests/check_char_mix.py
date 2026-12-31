"""SLV-2: one proof program holds one plain char. Two units, one built with
-fsigned-char and one with -funsigned-char: a proof that would join them is
refused (with a warm cache too), in both call directions; with the same
flags in both units the proofs see the char each unit sees. The same for
the contract in a library's receipt (STN-228): a program whose plain char
differs from the library's does not use it.
Usage: check_char_mix.py <pork> <data dir> <include dir>. Exit 77 when cbmc
is missing."""
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

MIX = "mixed plain char signedness (SLV-2): plain char is"


def run(pork, work, include, ref_flag, impl_flag, cache):
    db = work / f"db{ref_flag}{impl_flag}"
    db.mkdir()
    commands = [{"directory": str(work), "file": str(work / name),
                 "command": f"clang++ -std=c++23 {flag} -I{include} -c {name}"}
                for name, flag in (("ref.cpp", ref_flag), ("impl.cpp", impl_flag))]
    (db / "compile_commands.json").write_text(json.dumps(commands))
    out = subprocess.run([pork, "--color=never", "-p", str(db), "--silver", "--silver-eva=false",
                          "--silver-jobs=2", f"--silver-cache={cache}",
                          str(work / "impl.cpp"), str(work / "ref.cpp")],
                         capture_output=True, text=True)
    verdicts = {}
    for line in (out.stdout + out.stderr).splitlines():
        m = re.match(r"^\S+:\d+:\d+: (\w+): (.*)$", line)
        if m and m.group(1) != "error":
            verdicts[m.group(1)] = m.group(2)
    return verdicts


def main() -> int:
    pork, data, include = os.path.abspath(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3]
    if shutil.which("cbmc") is None:
        print("SKIP: cbmc is missing")
        return 77
    failures = []

    def expect(case, verdicts, name, check, what):
        got = verdicts.get(name, "(no verdict)")
        if not check(got):
            failures.append(f"{case}: {name}: expected {what}, got: {got}")

    silver = (lambda v: v == "silver", "silver")
    mixed = (lambda v: MIX in v, "a plain char mix")
    def notsilver(word):
        return (lambda v: v.startswith("stone: not silver") and word in v, f"not silver ({word})")

    with tempfile.TemporaryDirectory() as tmp:
        work = pathlib.Path(tmp)
        for name in ("ref.cpp", "impl.cpp"):
            shutil.copy(data / name, work / name)
        cache = work / "cache"
        cases = [
            ("signed", "-fsigned-char", "-fsigned-char",
             {"actual": notsilver("postcondition"), "divide": notsilver("division by zero"),
              "upward": silver, "reference": silver, "down": silver}),
            ("unsigned", "-funsigned-char", "-funsigned-char",
             {"actual": silver, "divide": silver, "upward": silver, "reference": silver, "down": silver}),
            # after the two above: the cache holds proofs of both units
            ("mixed", "-fsigned-char", "-funsigned-char",
             {"actual": mixed, "divide": mixed, "upward": mixed, "reference": silver, "down": silver}),
        ]
        for case, ref_flag, impl_flag, want in cases:
            verdicts = run(pork, work, include, ref_flag, impl_flag, cache)
            for name, (check, what) in want.items():
                expect(case, verdicts, name, check, what)

        # the receipt of a library built with a signed plain char
        for name in ("lib.cpp", "app.cpp"):
            shutil.copy(data / name, work / name)
        cxx = shutil.which("clang++") or shutil.which("c++")
        subprocess.run([cxx, "-std=c++23", "-fsigned-char", f"-I{include}", "-c", "lib.cpp", "-o", "lib.o"],
                       cwd=work, check=True)
        subprocess.run(["ar", "rcs", "liblib.a", "lib.o"], cwd=work, check=True)
        receipt = work / "lib.receipt"
        base = [pork, "--color=never", "--silver", "--silver-eva=false", "--no-silver-cache"]
        subprocess.run([*base, f"--receipt-out={receipt}", "--receipt-library=liblib.a", "lib.cpp", "--",
                        "-std=c++23", "-fsigned-char", f"-I{include}"], cwd=work, capture_output=True)
        if not receipt.exists():
            failures.append("receipt: --receipt-out wrote no receipt")
        for case, flags, check, what in (
                # the contract says 1: 12 / (1 - 1)
                ("receipt signed", ["-fsigned-char"], lambda v: "division by zero" in v, "a division by zero"),
                # STN-228: a client must match the receipt's target and flags.
                *[(f"receipt {flag}", flags,
                   lambda v: v.startswith("not-stone:") and "receipt mismatch for 'target'" in v,
                   "a target mismatch with the receipt")
                  for flag, flags in (("unsigned", ["-funsigned-char"]),
                                      ("packed", ["-fsigned-char", "-fpack-struct"]),
                                      ("short enums", ["-fsigned-char", "-fshort-enums"]),
                                      ("rounding", ["-fsigned-char", "-frounding-math"]))]):
            out = subprocess.run([*base, f"--receipt={receipt}", "app.cpp", "--", "-std=c++23", *flags],
                                 cwd=work, capture_output=True, text=True)
            m = re.search(r"^\S+: twelve: (.*)$", out.stdout + out.stderr, re.M)
            got = m.group(1) if m else "(no verdict)"
            if not check(got):
                failures.append(f"{case}: twelve: expected {what}, got: {got}")
    for f in failures:
        print("FAIL", f)
    if failures:
        return 1
    print("PASS char_mix")
    return 0


if __name__ == "__main__":
    sys.exit(main())
