#!/usr/bin/env python3
"""--dump-loan-summary prints the final loan summary of the named function,
and of the lambdas in it, to stderr, and changes no verdict.

    check_loan_dump.py <pork> <tests/data/loan_dump>
"""
import subprocess
import sys
from pathlib import Path

pork, data = sys.argv[1], Path(sys.argv[2])
source = data / "dump.cpp"


def run(*flags):
    p = subprocess.run([pork, "--color=never", *flags, str(source), "--", "-std=c++23"],
                       text=True, capture_output=True, timeout=120)
    return p.stdout, [line for line in p.stderr.splitlines() if not line.startswith("pork:")]


failures = []


def expect(name, lines):
    _, err = run(f"--dump-loan-summary={name}")
    got = [line.split(" at ", 1)[0] if line.startswith("loan summary of") else line for line in err]
    if got != lines:
        failures.append(f"{name}:\n  expected {lines}\n  got      {got}")


expect("add", ["loan summary of 'add'", "  verdict: accepted", "  summary: known",
               "  write: v (keeps pointees, addresses, positions)"])
# The lambda's write to what it captures is absolute, and keeps the flags.
expect("with_lambda", ["loan summary of 'lambda in with_lambda'", "  captures: v (by reference)",
                       "  verdict: accepted", "  summary: known",
                       "  absolute write: v (captured by reference) (keeps pointees, addresses, positions)",
                       "loan summary of 'with_lambda'", "  verdict: accepted", "  summary: known",
                       "  write: v (keeps pointees, addresses, positions)"])
expect("keep", ["loan summary of 'keep'", "  verdict: accepted", "  summary: known", "  write: out.s",
                "  stores in out.s: t[*] (exclusive)"])
expect("drop", ["loan summary of 'drop'", "  verdict: accepted", "  summary: known", "  write: p",
                "  may be empty after: p", "  may be empty after a throw: p"])
expect("pure", ["loan summary of 'pure'", "  verdict: accepted", "  summary: known, no effects"])
expect("bad", ["loan summary of 'bad'",
               "  verdict: rejected: changes 'v' while 'r' borrows 'v[*]' and is used later "
               "(changed at line 30, used at line 31)",
               "  summary: unknown (a call of it changes everything it reaches)"])
expect("nothing_by_this_name", [])

# No verdict changes, and without the flag nothing is printed.
plain_out, plain_err = run()
dump_out, _ = run("--dump-loan-summary=with_lambda")
if plain_out != dump_out:
    failures.append("the verdicts differ with --dump-loan-summary")
if any(line.startswith("loan summary") for line in plain_err):
    failures.append("a summary printed without --dump-loan-summary")

for f in failures:
    print("FAIL", f)
print("loan_dump:", "ok" if not failures else f"{len(failures)} failures")
sys.exit(1 if failures else 0)
