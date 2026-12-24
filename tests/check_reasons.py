#!/usr/bin/env python3
"""--reasons-out against the corpus (docs/reasons.md).

    check_reasons.py <pork> <corpus> [case ...]

Each case is run (Stone only: the Silver arguments are dropped) without and with
--reasons-out, and twice with it. It checks that
  - stdout, stderr and the exit status are the same with and without the flag,
  - the file is the same in both runs (deterministic),
  - each line is a JSON object with name, loc, verdict, reasons, callees, id,
  - the verdict in the file is the verdict on stdout,
  - for a not-stone function, today's reason (stdout) is the first in `reasons`,
    or, when it is "calls non-stone 'g'" / "dispatches to non-stone 'g'", the
    first in `callees` is a function named g,
  - a Stone or trusted function has empty `reasons` and `callees`,
  - each id in `callees` is an `id` in the same file,
  - the lines `// reasons: STN-n kind, ...` and `// callees: name ...` above a
    function's `// expect:`: the reasons are among the function's in that
    order (the first one first), the named functions among its callees.
    `// reasons:` with nothing means no reasons of its own.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as cc  # noqa: E402

LINE = re.compile(r"^(.*?):(\d+):(\d+): (.+?): (stone|not-stone|trusted|bronze|silver)(?:: (.*))?$")
DEMOTED = re.compile(r"^(?:calls|dispatches to) non-stone '(.*)'$")


def stone_args(extra):
    """The arguments without those that only concern Silver and Bronze (also
    --gold and --diamond, which prove: cc.pork_cache.PROVING)."""
    out = []
    for a in extra:
        if (a in cc.pork_cache.PROVING or a.startswith("--silver-") or
                a in ("--no-silver-cache", "--flow", "--flow-oracle")):
            continue
        out.append(a)
    return out


def run(pork, case, files, extra, reasons=None):
    # The corpus test's own command, so the run without the flag is shared
    # (pork_cache; a run with --reasons-out writes a file and is never cached).
    cmd = cc.stone_command(pork, case, files, stone_args(extra))
    if reasons:
        cmd.insert(2, f"--reasons-out={reasons}")
    return cc.pork_cache.run(cmd)


HELP = re.compile(r" \[HLP-[A-Z0-9-]+(?:, HLP-[A-Z0-9-]+)*\]$")


def first_reason(text):
    """Today's reason without the help entries last on the line (` [HLP-…]`)
    and the assumptions ("...; assuming ...")."""
    return HELP.sub("", text).split("; assuming ")[0] if text else ""


REASONS = re.compile(r"^\s*// reasons:(.*)$")
CALLEES = re.compile(r"^\s*// callees:(.*)$")
EXPECT = re.compile(r"^\s*// expect:")


def wanted(files):
    """(file, function line) -> (reasons [(rule, kind)] or None, callees [name])."""
    out = {}
    for f in files:
        lines = f.read_text().splitlines()
        for i, line in enumerate(lines):
            if not EXPECT.match(line) or i + 1 >= len(lines):
                continue
            reasons, callees, j = None, [], i - 1
            while j >= 0 and (REASONS.match(lines[j]) or CALLEES.match(lines[j]) or EXPECT.match(lines[j])):
                if m := REASONS.match(lines[j]):
                    reasons = [tuple(x.split()) for x in m.group(1).split(",") if x.strip()]
                elif m := CALLEES.match(lines[j]):
                    callees = m.group(1).split()
                j -= 1
            if reasons is not None or callees:
                out[(f.resolve(), i + 2)] = (reasons, callees)
    return out


def check_case(pork, case, files, extra):
    errors = []
    with tempfile.TemporaryDirectory() as d:
        a, b = Path(d) / "a.jsonl", Path(d) / "b.jsonl"
        plain = run(pork, case, files, extra)
        with_a = run(pork, case, files, extra, a)
        with_b = run(pork, case, files, extra, b)
        if (plain.returncode, plain.stdout, plain.stderr) != (with_a.returncode, with_a.stdout, with_a.stderr):
            errors.append("stdout, stderr or exit status differs with --reasons-out")
        if plain.returncode == 2:
            return errors  # analysis error: no file to check (the same with and without the flag)
        if not a.exists() or a.read_bytes() != b.read_bytes():
            return errors + ["the file differs between two runs"]
        rows = []
        for n, line in enumerate(a.read_text().splitlines(), 1):
            try:
                row = json.loads(line)
            except json.JSONDecodeError as e:
                errors.append(f"line {n}: not JSON: {e}")
                continue
            missing = {"name", "loc", "verdict", "reasons", "callees", "id"} - row.keys()
            if missing:
                errors.append(f"line {n}: missing {sorted(missing)}")
                continue
            rows.append(row)
    ids = {r["id"]: r for r in rows}
    if len(ids) != len(rows):
        errors.append("an id occurs twice")
    by_place = {}
    for r in rows:
        _, line, col = r["loc"].rsplit(":", 2)
        by_place[(r["name"], int(line), int(col))] = r
    for line in plain.stdout.splitlines():
        m = LINE.match(line)
        if not m:
            continue
        key = (m.group(4), int(m.group(2)), int(m.group(3)))
        r = by_place.get(key)
        if r is None:
            errors.append(f"{m.group(4)} ({m.group(2)}:{m.group(3)}): not in the file")
            continue
        verdict = m.group(5)
        want = "stone" if verdict in ("bronze", "silver") else verdict
        if r["verdict"] != want:
            errors.append(f"{r['name']}: verdict {r['verdict']} in the file, {verdict} on stdout")
        if want != "not-stone":
            if r["reasons"] or r["callees"]:
                errors.append(f"{r['name']}: {want} but reasons or callees in the file")
            continue
        today = first_reason(m.group(6))
        d = DEMOTED.match(today)
        if d:
            first = r["callees"][0] if r["callees"] else ""
            if not first.startswith(d.group(1) + "@"):
                errors.append(f"{r['name']}: stdout says '{today}', first callee is '{first}'")
        elif not r["reasons"] or r["reasons"][0]["text"] != today:
            got = r["reasons"][0]["text"] if r["reasons"] else "(none)"
            errors.append(f"{r['name']}: stdout says '{today}', first reason is '{got}'")
    for r in rows:
        for c in r["callees"]:
            if c not in ids:
                errors.append(f"{r['name']}: callee {c} is not an id in the file")
    for (path, line), (reasons, callees) in wanted(files).items():
        row = next((r for r in rows if Path(r["loc"].rsplit(":", 2)[0]).resolve() == path
                    and int(r["loc"].rsplit(":", 2)[1]) == line), None)
        if row is None:
            errors.append(f"{path.name}:{line}: no function in the file")
            continue
        got = [(x["rule"], x["kind"]) for x in row["reasons"] if x["kind"] != "not-analysed"]
        if reasons == []:
            if got:
                errors.append(f"{row['name']}: reasons {got}, expected none")
        elif reasons is not None:
            it = iter(got)
            if not got or got[0] != reasons[0] or not all(w in it for w in reasons):
                errors.append(f"{row['name']}: reasons {got}, expected {reasons} in that order")
        names = [c.split("@")[0] for c in row["callees"]]
        for c in callees:
            if c not in names:
                errors.append(f"{row['name']}: callee {c} not in {names}")
    return errors


def main():
    pork, corpus = sys.argv[1], Path(sys.argv[2])
    chosen = set(sys.argv[3:])
    jobs = []
    for case in sorted(corpus.iterdir()):
        if chosen and case.name not in chosen:
            continue
        files = cc.case_files(case)
        if not files or cc.error_expectations([*files, *cc.header_files(case)]):
            continue  # a case that expects an analysis error has no file
        jobs.append((case, files, cc.extra_args(files)))
    with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
        results = list(pool.map(lambda j: check_case(pork, *j), jobs))
    failed = 0
    for (case, _, _), errors in zip(jobs, results):
        print(f"{'FAIL' if errors else 'PASS'} {case.name}")
        for e in errors[:10]:
            print(f"    {e}")
        failed += bool(errors)
    print(f"{len(jobs) - failed} of {len(jobs)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
