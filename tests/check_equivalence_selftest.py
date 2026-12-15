#!/usr/bin/env python3
"""Self-test of tests/check_equivalence.py, positive and negative:

  - plus_one is compared and equal, and the summary counts it;
  - its C translation changed to x + 2 is DIFFERENT, with ESBMC's inputs
    bit-exact and the difference confirmed by running them (gcc, g++);
  - the reachability version of a C program (its marker would end every
    path) is not compared, and an equality no path reaches is vacuous;
  - twice_clamped calls clamp_to_ten through its contract: trusted, not
    compared; clamp_to_ten itself is compared;
  - use_outside calls a trusted function through a macro: trusted;
  - a source that does not compile is an error, with exit status 2, as is a
    run in which nothing was compared;
  - natively (check_native.py, gcc and g++): plus_one is the same for every
    input, its translation changed to x + 2 is DIFFERENT with the inputs
    printed, and --replay of those inputs gives the difference again.

Usage: check_equivalence_selftest.py <pork>. Exit 77 without esbmc.
"""

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = HERE / "data" / "equivalence"
sys.path.insert(0, str(HERE))
import check_equivalence  # noqa: E402
import check_native  # noqa: E402


def run(pork, keep, *sources):
    p = subprocess.run([sys.executable, "-I", str(HERE / "check_equivalence.py"), pork,
                        *map(str, sources), "--keep", str(keep), "--timeout", "120"],
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def run_native(pork, keep, *sources):
    p = subprocess.run([sys.executable, "-I", str(HERE / "check_native.py"), pork, *map(str, sources),
                        "--keep", str(keep)], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    if shutil.which("esbmc") is None:
        print("esbmc not found")
        return 77
    pork = sys.argv[1]
    failures = []

    def expect(cond, what, out=""):
        print(("ok    " if cond else "FAIL  ") + what)
        if not cond:
            failures.append(what)
            if out:
                print("    " + out.strip().replace("\n", "\n    "))

    work = Path(tempfile.mkdtemp(prefix="pork-eq-self-"))
    try:
        status, out = run(pork, work / "a", DATA / "plus_one.cpp", DATA / "contract.cpp", DATA / "trusted.cpp")
        expect(re.search(r"^equal\s+plus_one\.cpp: plus_one$", out, re.M), "plus_one is equal", out)
        expect(re.search(r"^equal\s+contract\.cpp: clamp_to_ten$", out, re.M), "clamp_to_ten is equal", out)
        expect(re.search(r"^trusted\s+contract\.cpp: twice_clamped\b", out, re.M)
               and not re.search(r"^(?:equal|DIFFERENT)\s+contract\.cpp: twice_clamped", out, re.M),
               "twice_clamped is trusted (contract), not compared", out)
        expect(re.search(r"^trusted\s+trusted\.cpp: use_outside\s+\(calls trusted functions \(contracts\): outside__",
                         out, re.M), "use_outside calls a trusted function through its macro: trusted", out)
        expect("__VERIFIER_nondet" not in re.sub(r".*twice_clamped.*", "", out),
               "inputs made by pork_harness do not make a function trusted", out)
        m = re.search(r"^summary: compared (\d+)", out, re.M)
        expect(m and int(m.group(1)) >= 2 and status == 0, "summary counts the compared functions, exit 0", out)

        expect(len(re.findall(r"^\w+\s+plus_one\.cpp: plus_one\b", out, re.M)) == 1,
               "plus_one is compared once (not its reachability version)", out)

        # The C translation of plus_one, changed to x + 2: DIFFERENT; with a
        # check that never holds before the result: vacuous.
        opts = type("Opts", (), {"only": None, "unwind": 6, "timeout": 120})
        changed = 0
        for c_file in sorted((work / "a" / "plus_one" / "c").glob("silver_*.c")):
            text = c_file.read_text()
            if "#define PORK_REACH_" in text or "(x + ((unsigned int)1))" not in text:
                continue
            never = c_file.with_name("never_" + c_file.name)
            never.write_text(text.replace("return (x + ((unsigned int)1));",
                                          '__CPROVER_assert(0, "never"); return (x + ((unsigned int)1));'))
            verdict, _, detail = check_equivalence.compare_c_file(never, DATA / "plus_one.cpp", opts)
            expect(verdict == "vacuous", f"a check that never holds in {c_file.name} is vacuous",
                   f"{verdict}: {detail}")
            mutant = c_file.with_name("mutant_" + c_file.name)
            mutant.write_text(text.replace("(x + ((unsigned int)1))", "(x + ((unsigned int)2))"))
            verdict, name, detail = check_equivalence.compare_c_file(mutant, DATA / "plus_one.cpp", opts)
            expect(verdict == "DIFFERENT" and name == "plus_one", f"x + 2 in {c_file.name} is DIFFERENT",
                   f"{verdict}: {detail}")
            expect(re.search(r"^input [0-9a-f]+$", detail or "", re.M) and "confirmed natively" in detail,
                   "with its inputs bit-exact, and confirmed by running them (gcc, g++)", f"{verdict}: {detail}")
            changed += 1
        expect(changed > 0, "a C translation of plus_one to change")

        # Natively: the same C programs, built with gcc and run against g++.
        status, out = run_native(pork, work / "n", DATA / "plus_one.cpp")
        expect(re.search(r"^same\s+plus_one\.cpp: plus_one\s+\(2000 inputs", out, re.M) and status == 0,
               "natively, plus_one is the same for 2000 inputs", out)
        for c_file in sorted((work / "n" / "plus_one" / "c").glob("silver_*.c")):
            text = c_file.read_text()
            if ".native" in c_file.name or "#define PORK_REACH_" in text or "(x + ((unsigned int)1))" not in text:
                continue
            mutant = c_file.with_name("mutant_" + c_file.name)
            mutant.write_text(text.replace("(x + ((unsigned int)1))", "(x + ((unsigned int)2))"))
            exe, name, why = check_native.build(mutant, DATA / "plus_one.cpp", mutant.read_text(), None)
            verdict, detail = check_native.compare(exe, 200, 1) if exe else ("unbuilt", why)
            expect(verdict == "DIFFERENT" and "pork-eq: result" in detail,
                   f"natively, x + 2 in {c_file.name} is DIFFERENT", f"{verdict}: {detail}")
            m = re.search(r"^input (\S+)$", detail, re.M)
            again = check_native.compare(exe, 1, 1, m.group(1)) if exe and m else ("none", "")
            expect(again[0] == "DIFFERENT", "and --replay of its inputs gives it again", f"{again}")
            break
        else:
            expect(False, "a C translation of plus_one to change natively")

        status, out = run(pork, work / "b", DATA / "broken.cpp")
        expect(re.search(r"^error\s+broken\.cpp: generating the C programs failed", out, re.M) and status == 2,
               "a source that does not compile is an error, exit 2", out)
        expect(re.search(r"^summary: compared 0", out, re.M), "and nothing is compared", out)
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print("PASS" if not failures else f"FAIL {len(failures)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
