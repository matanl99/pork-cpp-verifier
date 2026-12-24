#!/usr/bin/env python3
"""SLV-21: a function has one contract.

    check_contract_twice.py <pork>

  - a --contracts file that defines a function of contracts/std.c stops
    --silver with one error that names the function and both files, and no
    verdict,
  - so do two --contracts files that define the same function,
  - a static helper of the same name in two files is no clash, and neither
    is a contract for a function that no other file defines.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


SOURCE = """#include <cmath>
double external(double x);
double half(double x) { return external(x) / 2.0; }
double rounded(double x) { return std::round(x); }
"""
TRUST = "external\nstd::round\n"
OWN = """#include "pork_contracts.h"
static double helper(double x) { return x; }
double external__double(double x) {
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r == helper(r));
  return r;
}
"""
ROUND = """#include "pork_contracts.h"
static double helper(double x) { return x; }
double std__round__double(double x) {
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r == helper(r));
  return r;
}
"""


def run(pork, work, *contracts):
    cmd = [pork, "--silver", "--no-silver-cache", "--silver-eva=false", "--color=never", "--no-std-trust",
           "--trust", str(work / "t.trust")]
    for c in contracts:
        cmd += ["--contracts", str(work / c)]
    cmd += [str(work / "a.cpp"), "--", "-std=c++23"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=300)


def main():
    pork = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / "a.cpp").write_text(SOURCE)
        (work / "t.trust").write_text(TRUST)
        (work / "own.c").write_text(OWN)
        (work / "round.c").write_text(ROUND)
        (work / "again.c").write_text(OWN)

        ok = run(pork, work, "own.c")
        check(ok.returncode == 0 and "half: silver" in ok.stdout and "has a contract in both" not in ok.stderr,
              f"a contract of its own, with a static helper as in std.c: {ok.stdout}{ok.stderr}")

        std = run(pork, work, "own.c", "round.c")
        check(std.returncode != 0 and "--contracts: 'std__round__double' has a contract in both " in std.stderr and
              "std.c and " in std.stderr and "round.c" in std.stderr,
              f"a contract that std.c also has: {std.stdout}{std.stderr}")
        check("half:" not in std.stdout and "rounded:" not in std.stdout, f"no verdict after the error: {std.stdout}")

        two = run(pork, work, "own.c", "again.c")
        check(two.returncode != 0 and "--contracts: 'external__double' has a contract in both " in two.stderr and
              "own.c and " in two.stderr and "again.c" in two.stderr,
              f"the same contract in two files: {two.stdout}{two.stderr}")


main()
for f in failures:
    print("FAIL:", f)
sys.exit(1 if failures else 0)
