#!/usr/bin/env python3
"""Compare Silver's verdicts with exhaustive runs of small programs.

Each case file (tests/exhaustive/) holds functions with contracts and,
inside #ifdef PORK_EXHAUSTIVE, a reference check per function written by
hand (include/pork/exhaustive.hpp). The check runs the function for every
pair of 8-bit inputs: inputs that do not meet the precondition are
skipped, the postcondition is checked on the others, and a sanitizer
(ASan, UBSan, _GLIBCXX_ASSERTIONS) stops the run at a run-time error.
A comment `// reference: holds` or `// reference: broken` right before a
function says what its check shall find, so that a mistake in a check, or
a check that allows no input, fails this test as well.

pork --silver (no cache, one job) runs on the same file. Per function:

  FALSE-ACCEPT  Silver proved it, and an allowed input breaks the
                contract or hits a run-time error (fails the test; the
                witness, the flags, pork's version and verdict follow, and
                --keep DIR keeps the translated C)
  caught        not proved (an error), and the reference breaks it
  ok            proved, and the reference holds
  imprecise     not proved (an error), but the reference holds (the
                contracts are weaker than the code, or Silver is too strict)
  timeout       no answer or a model limit
  unsupported   not translated
  callee        relies on a contract that is not proved
  not-stone     no Silver attempt
  not-run       --skip-pork

This covers only the functions and the inputs examined.

Usage:
  check_exhaustive.py <pork> <file.cpp>... [--keep DIR] [--cxx clang++]
                      [--skip-pork] [--pretend-silver NAME]...
                      [--results-out FILE] [--only NAME]...
--results-out writes one line per function (file, function, category,
whether the reference breaks the contract, pork's verdict with its
assumptions) after a header with the tool versions and the run's limits;
tests/check_exhaustive_baseline.py compares it with a reviewed baseline.
--only runs the reference and the comparison for these functions only (pork
with --silver-function for them).
--pretend-silver gives NAME the verdict silver whatever pork says: the self
test, which shall fail with a witness. Status 1 on FALSE-ACCEPT or a
reference error, 2 when nothing was compared.
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
INCLUDE = HERE.parent / "include"
CXXFLAGS = ["-std=c++23", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-D_GLIBCXX_ASSERTIONS", "-DPORK_EXHAUSTIVE", f"-I{INCLUDE}"]
PORK_FLAGS = ["--silver", "--silver-jobs=1", "--no-silver-cache"]
REFERENCE = re.compile(r"^\s*//\s*reference:\s*(holds|broken)\s*$")
FUNCTION = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
OUTPUT = re.compile(r"^(.*):(\d+):(\d+): (.+?): (silver|bronze|stone|not-stone|trusted)(?: \((?:[^()]|\([^()]*\))*\))?(?:: (.*))?$")


def expectations(path):
    """Function name -> 'holds' or 'broken', from the comments."""
    out = {}
    lines = path.read_text().splitlines()
    for i, line in enumerate(lines):
        m = REFERENCE.match(line)
        if not m:
            continue
        for nxt in lines[i + 1:]:
            if nxt.strip().startswith("//") or not nxt.strip():
                continue
            f = FUNCTION.search(nxt)
            if f:
                out[f.group(1)] = m.group(1)
            break
    return out


def reference(path, cxx, work):
    """Case name -> dict(allowed, broken, branches, witness, crashed)."""
    exe = Path(work) / path.stem
    build = subprocess.run([cxx, *CXXFLAGS, str(path), "-o", str(exe)], capture_output=True, text=True)
    if build.returncode != 0:
        raise RuntimeError(f"{path.name}: reference does not build:\n{build.stderr}")
    names = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()
    results = {}
    for name in names:
        run = subprocess.run([str(exe), name], capture_output=True, text=True)
        r = {"allowed": 0, "broken": 0, "branches": 0, "witness": None, "crashed": None, "stderr": ""}
        for line in run.stdout.splitlines():
            key, _, rest = line.partition(" ")
            if key in ("allowed", "broken", "branches"):
                r[key] = int(rest)
            elif key == "witness":
                r["witness"] = rest
            elif key == "crashed":
                r["crashed"] = rest
        if run.returncode != 0 and r["crashed"] is None:
            r["crashed"] = "?"
        if r["crashed"] is not None:
            r["stderr"] = "\n".join(run.stderr.splitlines()[:12])
        results[name] = r
    return results


def tool_versions(pork):
    """One line: pork, cbmc and esbmc versions, and the flags of the run."""
    def first(cmd):
        try:
            out = subprocess.run(cmd, capture_output=True, text=True, timeout=30).stdout.strip().splitlines()
            return out[0] if out else "?"
        except (OSError, subprocess.TimeoutExpired):
            return "absent"
    return (f"{first([pork, '--version'])}; cbmc {first(['cbmc', '--version'])}; "
            f"esbmc {first(['esbmc', '--version'])}; flags {' '.join(PORK_FLAGS)} (default limits)")


def pork_verdicts(pork, path, keep, only=()):
    cmd = [pork, *PORK_FLAGS, *(f"--silver-function={n}" for n in only)]
    if keep:
        d = Path(keep) / path.stem
        d.mkdir(parents=True, exist_ok=True)
        cmd.append(f"--keep-c={d}")
    cmd += [str(path), "--", "-std=c++23", f"-I{INCLUDE}"]
    run = subprocess.run(cmd, capture_output=True, text=True)
    out = {}
    for line in run.stdout.splitlines():
        m = OUTPUT.match(line)
        if m:
            out[m.group(4)] = (m.group(5), line.split(": ", 2)[-1] if ": " in line else line)
    return out, cmd


def category(verdict, detail, violated):
    if verdict == "silver":
        return "FALSE-ACCEPT" if violated else "ok"
    if verdict in ("not-stone", "trusted"):
        return "not-stone"
    if "not silver (error)" in detail or "not silver (contradiction)" in detail:
        return "caught" if violated else "imprecise"
    if "no answer" in detail or "model limit" in detail or "timeout" in detail:
        return "timeout"
    if "not supported" in detail or "outside Silver" in detail:
        return "unsupported"
    if "callee" in detail or "relies on" in detail:
        return "callee"
    return "not-stone"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pork")
    ap.add_argument("files", nargs="+")
    ap.add_argument("--keep")
    ap.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    ap.add_argument("--skip-pork", action="store_true")
    ap.add_argument("--pretend-silver", action="append", default=[])
    ap.add_argument("--results-out")
    ap.add_argument("--only", action="append", default=[])
    args = ap.parse_args()
    rows = []

    version = subprocess.run([args.pork, "--version"], capture_output=True, text=True).stdout.strip().splitlines()
    version = version[0] if version else "?"
    failed = False
    compared = 0
    counts = {}
    with tempfile.TemporaryDirectory(prefix="pork_exhaustive_") as work:
        for f in args.files:
            path = Path(f).resolve()
            want = expectations(path)
            try:
                ref = reference(path, args.cxx, work)
            except RuntimeError as e:
                print(e)
                failed = True
                continue
            if args.only:
                ref = {n: r for n, r in ref.items() if n in args.only}
                if not ref:
                    continue
            verdicts, cmd = ({}, []) if args.skip_pork else pork_verdicts(args.pork, path, args.keep, args.only)
            for name, r in ref.items():
                violated = r["broken"] > 0 or r["crashed"] is not None
                note = (f"allowed {r['allowed']}, broken {r['broken']}, branches {r['branches']}"
                        + (f", crashed at {r['crashed']}" if r["crashed"] is not None else ""))
                if r["allowed"] == 0:
                    print(f"ERROR {path.name} {name}: no input meets the precondition")
                    failed = True
                    continue
                expected = want.get(name)
                if expected is None:
                    print(f"ERROR {path.name} {name}: no `// reference:` comment")
                    failed = True
                    continue
                if (expected == "broken") != violated:
                    print(f"ERROR {path.name} {name}: the reference says {'broken' if violated else 'holds'}, "
                          f"the comment {expected} ({note})")
                    failed = True
                    continue
                if args.skip_pork and name not in args.pretend_silver:
                    level, detail = "not-run", ""
                else:
                    level, detail = verdicts.get(name, ("missing", "no verdict"))
                if name in args.pretend_silver:
                    level, detail = "silver", "silver (pretended)"
                cat = "not-run" if level == "not-run" else (
                    "missing" if level == "missing" else category(level, detail, violated))
                counts[cat] = counts.get(cat, 0) + 1
                rows.append((path.name, name, cat, "1" if violated else "0", detail))
                print(f"{cat:12} {path.name} {name}: {note}; pork: {detail}")
                if cat == "missing":
                    failed = True
                if cat == "FALSE-ACCEPT":
                    failed = True
                    if r["witness"]:
                        print(f"  witness (a b values): {r['witness']}")
                    if r["crashed"] is not None:
                        print(f"  run-time error at input (a b): {r['crashed']}\n{r['stderr']}")
                    print(f"  reference: {args.cxx} {' '.join(CXXFLAGS)} {path}")
                    print(f"  pork: {version}: {' '.join(cmd) if cmd else '(not run)'}")
                    if args.keep:
                        print(f"  C kept in {Path(args.keep) / path.stem}")
                if cat not in ("not-run", "missing"):
                    compared += 1
    if args.results_out:
        with open(args.results_out, "w") as out:
            out.write(f"# {tool_versions(args.pork)}\n")
            out.write("# file\tfunction\tcategory\tviolated\tpork\n")
            for row in rows:
                out.write("\t".join(x.replace("\t", " ") for x in row) + "\n")
    print("summary: " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())) +
          " (only the functions and inputs examined)")
    if failed:
        return 1
    if compared == 0 and not args.skip_pork:
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
