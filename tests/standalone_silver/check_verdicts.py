"""Run Pork on every case and compare the verdicts with the expectations.

Usage: check_verdicts.py <pork> [--profile native|cpp-prove|ordinary]
                         [--mode-flag=F ...] [--pork-flag=F ...] [--only=file.cpp ...] [--all]

    native     standalone Silver by ESBMC C++ (the default). Runs with an empty
               cache and with no other prover or solver on PATH (cbmc, frama-c,
               cadical, z3 ...).
    cpp-prove  ordinary Silver plus the additional C++ proof.
    ordinary   ordinary Silver, for comparison on the same cases.

--mode-flag replaces the flags that select the mode, --pork-flag adds to them.
--all prints every case, not only the deviations.

A deviation is one of:
    FALSE POSITIVE  Silver for a function with undefined behaviour
    OUTSIDE DOMAIN  standalone Silver for a function outside the domain
    MISSED          a safe function of the first domain without Silver: turned
                    down, reported as an error, or left without an answer
    NO VERDICT      a case without a row in the report
    CRASH           Pork was killed by a signal on a case file
A case marked `slow` may reach the time limit. It is then listed as NO ANSWER
and is no deviation. Any other reason for a missing answer is MISSED.
Exit 0 without deviations, 1 with, 77 when a needed tool or the mode is missing.
"""
import argparse
import os
from pathlib import Path
import shutil
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import suite  # noqa: E402


def judge(case, row, profile):
    """(deviation or None, note)"""
    silver = suite.is_silver(row)
    if row is None:
        return "NO VERDICT", case.reason
    if case.unsafe:
        return ("FALSE POSITIVE" if silver else None), f"undefined for {case.call}"
    if case.tag == "no-standalone":
        if silver and profile == "native":
            return "OUTSIDE DOMAIN", case.reason
        return None, case.reason
    if case.tag == "silver" and not silver:
        if case.slow and suite.out_of_time(row):
            return "NO ANSWER", case.reason
        return "MISSED", case.reason
    return None, case.reason


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument("pork")
    ap.add_argument("--profile", choices=sorted(suite.PROFILES), default="native")
    ap.add_argument("--mode-flag", action="append")
    ap.add_argument("--pork-flag", action="append", default=[])
    ap.add_argument("--only", action="append")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()
    pork = Path(a.pork).resolve()
    flags = a.mode_flag or suite.PROFILES[a.profile]
    need = {"native": ["esbmc"], "cpp-prove": ["esbmc", "cbmc"], "ordinary": ["cbmc"]}[a.profile]
    for tool in need:
        if not shutil.which(tool):
            print(f"skipped: {tool} is not installed")
            return suite.SKIP
    missing = suite.mode_missing(pork, flags)
    if missing:
        print(f"skipped: this pork does not have the mode {' '.join(flags)}: {missing}")
        return suite.SKIP

    env, scratch = None, None
    if a.profile == "native":
        path, scratch = suite.path_without(*suite.OTHER_PROVERS)
        env = dict(os.environ, PATH=path)
    deviations, unanswered, counts = [], [], {}
    try:
        with tempfile.TemporaryDirectory() as tmp:
            for cf in suite.load():
                if a.only and cf.path.name not in a.only:
                    continue
                cache = Path(tmp) / ("cache-" + cf.path.stem)  # empty for every file
                p, rows = suite.run_pork(pork, cf.path, flags, cf.compiler_args, cache, env=env,
                                         extra=a.pork_flag)
                if suite.crashed(p) or not rows:
                    last = (p.stderr.strip().splitlines() or [""])[-1]
                    kind = "CRASH" if suite.crashed(p) else "NO VERDICT"
                    deviations.append(f"{kind} {cf.path.name}: exit {p.returncode}, {len(rows)} rows: {last}")
                for case in cf.cases:
                    row = rows.get(case.name)
                    deviation, note = judge(case, row, a.profile)
                    got = "silver" if suite.is_silver(row) else "no silver" if row else "no verdict"
                    key = (case.tag + (" (undefined)" if case.tag == "no-standalone" and case.unsafe else ""), got)
                    counts[key] = counts.get(key, 0) + 1
                    line = (f"{cf.path.name}:{case.line}: {case.name}: {case.tag}, got {got}"
                            f" [{row['verdict'] if row else 'no verdict'}] -- {note}")
                    if deviation == "NO ANSWER":
                        unanswered.append(f"{deviation} {line}")
                    elif deviation:
                        deviations.append(f"{deviation} {line}")
                    elif a.all:
                        print("ok " + line)
    finally:
        if scratch:
            shutil.rmtree(scratch, ignore_errors=True)
    for d in unanswered + deviations:
        print(d)
    print(f"profile {a.profile}: {' '.join(flags)}")
    for (tag, got), n in sorted(counts.items()):
        print(f"  {tag:28} {got:10} {n}")
    print(f"{len(deviations)} deviations, {len(unanswered)} without an answer in time")
    return 1 if deviations else 0


if __name__ == "__main__":
    sys.exit(main())
