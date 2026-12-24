#!/usr/bin/env python3
"""STN-128: only pork's own annotation header (its exact text) is exempt from
the rule on code hidden with PORK_ANALYSIS. A project file of the same name,
or an older copy of pork's, is project code.

STN-256: a project macro that pork's header expands can declare the
project's own function with the header's contract annotation; it stays an
ordinary function (macro.cpp, macro.c).

    check_annotation_copy.py <pork> <repo>
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

pork, repo = sys.argv[1], Path(sys.argv[2])
data = repo / "tests/data/annotation_copy"
failures = []


def verdicts(source, include, std="-std=c++23"):
    p = subprocess.run([pork, "--hints=no", "--color=never", str(source), "--", std, f"-I{include}"],
                       text=True, capture_output=True, timeout=120)
    return {line.split(": ")[1]: line.split(": ", 2)[2] for line in p.stdout.splitlines()
            if line.count(": ") >= 2 and not line.startswith("pork:")}


def expect(got, name, start, part=""):
    v = got.get(name, "")
    if not v.startswith(start) or part not in v:
        failures.append(f"{name}: expected '{start}' with '{part}', got '{v}'")


hint = "a pork/annotations header other than the one this pork was built with"

# A project's own pork/annotations.hpp that hides code.
got = verdicts(data / "use.cpp", data / "own")
expect(got, "first", "not-stone", "(STN-128): " + hint)
expect(got, "call", "not-stone", "(STN-128)")

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    program = tmp / "twice.cpp"
    program.write_text("#include <pork/annotations.hpp>\n"
                       "int twice(int x) { PORK_PRE(x < 1000 && x > -1000); return 2 * x; }\n")
    c_program = tmp / "twice.c"
    c_program.write_text("#include <pork/annotations.h>\n"
                         "int twice(int x) { PORK_PRE(x < 1000 && x > -1000); return 2 * x; }\n")
    # pork's own headers, and an exact copy of them elsewhere: exempt.
    copy = tmp / "copy/pork"
    copy.mkdir(parents=True)
    for name in ("annotations.hpp", "annotations.h"):
        shutil.copy(repo / "include/pork" / name, copy / name)
    for include in (repo / "include", tmp / "copy"):
        expect(verdicts(program, include), "twice", "stone")
        expect(verdicts(c_program, include, "-std=c11"), "twice", "stone")
    # A copy that differs by one comment: project code.
    old = tmp / "old/pork"
    old.mkdir(parents=True)
    for name in ("annotations.hpp", "annotations.h"):
        (old / name).write_text("// an older copy\n" + (repo / "include/pork" / name).read_text())
    expect(verdicts(program, tmp / "old"), "twice", "not-stone", "(STN-128): " + hint)
    expect(verdicts(c_program, tmp / "old", "-std=c11"), "twice", "not-stone", "(STN-128): " + hint)

# A project macro expanded inside pork's header (STN-256).
for source, std in ((data / "macro.cpp", "-std=c++23"), (data / "macro.c", "-std=c11")):
    got = verdicts(source, repo / "include", std)
    expect(got, "twice", "not-stone", "my_pre")
    expect(got, "my_pre" if std == "-std=c11" else "app::my_pre", "not-stone", "counter")

for f in failures:
    print("FAIL", f)
print("annotation_copy:", "ok" if not failures else f"{len(failures)} failures")
sys.exit(1 if failures else 0)
