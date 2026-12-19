"""SLV-2: one proof program holds one plain char. Two units, one built with
-fsigned-char and one with -funsigned-char: a proof that would join them is
refused (with a warm cache too), in both call directions; with the same
flags in both units the proofs see the char each unit sees.
Usage: check_char_mix.py <pork> <data dir> <include dir>. Exit 77 when cbmc
is missing."""
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

MIX = "cannot translate to one C program: plain char is"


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
    pork, data, include = sys.argv[1], pathlib.Path(sys.argv[2]), sys.argv[3]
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
    for f in failures:
        print("FAIL", f)
    if failures:
        return 1
    print("PASS char_mix")
    return 0


if __name__ == "__main__":
    sys.exit(main())
