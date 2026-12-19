#!/usr/bin/env python3
"""--verdicts-out against the corpus (docs/verdicts.md).

    check_verdicts.py [--silver] <pork> <corpus> [case ...]

Without --silver each case runs at Stone (the Silver arguments are dropped);
with it, each named case runs as its corpus test does (default: the cases in
SILVER_CASES). A case is run without and with --verdicts-out. It checks that
  - stdout, stderr and the exit status are the same with and without the flag,
  - each line is a JSON object with name, loc, level, verdict, size_bound,
    no_answer, assuming and derived,
  - each verdict line on stdout is `loc: name: verdict` of a line in the file
    (the help entries left out), and the file has no other lines,
  - `level` is the verdict's first word,
  - each assumption has a kind of KINDS, and no assumption is `unknown`: a new
    form of assumption needs its kind (core/Assumptions.cpp),
  - `derived` is never an assumption on the verdict line.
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
from check_reasons import stone_args  # noqa: E402

LINE = re.compile(r"^(.*?:\d+:\d+): (.+?): ((?:stone|not-stone|trusted|bronze|silver)\b.*)$")
HELP = re.compile(r" \[HLP-[A-Z0-9-]+(?:, HLP-[A-Z0-9-]+)*\]$")
KINDS = {"trusted", "io", "bound", "derived"}
FIELDS = {"name", "loc", "level", "verdict", "size_bound", "no_answer", "assuming", "derived"}
# Cases with the Silver forms of assumption: size bounds, input and output,
# loops of a constant count (derived), a timeout.
SILVER_CASES = ["271_silver_loop_counter.cpp", "382_silver_array_loop.cpp", "704_silver_return_counter_bound.cpp",
                "706_silver_local_streams.cpp", "698_silver_input.cpp", "279_silver_vector_growth.cpp"]


def run(pork, case, files, extra, silver, out=None):
    args = cc.with_silver_level(extra) if silver else stone_args(extra)
    cmd = cc.stone_command(pork, case, files, args)
    if silver:
        cmd = [*cc.memory_cap(), *cmd]
    if out:
        cmd.insert(cmd.index(str(pork)) + 1, f"--verdicts-out={out}")
        return subprocess.run(cmd, capture_output=True, text=True)
    return cc.pork_cache.run(cmd)


def check_case(pork, case, files, extra, silver):
    errors = []
    with tempfile.TemporaryDirectory() as d:
        out = Path(d) / "v.jsonl"
        plain = run(pork, case, files, extra, silver)
        with_out = run(pork, case, files, extra, silver, out)
        if (plain.returncode, plain.stdout, plain.stderr) != (with_out.returncode, with_out.stdout, with_out.stderr):
            # Silver: a timeout may differ between two runs; compare the verdicts only.
            if not silver or plain.returncode != with_out.returncode:
                errors.append("stdout, stderr or exit status differs with --verdicts-out")
        if plain.returncode == 2:
            return errors
        if not out.exists():
            return errors + ["no file"]
        rows = []
        for n, line in enumerate(out.read_text().splitlines(), 1):
            try:
                row = json.loads(line)
            except json.JSONDecodeError as e:
                errors.append(f"line {n}: not JSON: {e}")
                continue
            if missing := FIELDS - row.keys():
                errors.append(f"line {n}: missing {sorted(missing)}")
                continue
            rows.append(row)
    lines = {(m.group(1), m.group(2)): HELP.sub("", m.group(3))
             for m in map(LINE.match, with_out.stdout.splitlines()) if m}
    in_file = set()
    for r in rows:
        key = (r["loc"], r["name"])
        in_file.add(key)
        if key not in lines:
            errors.append(f"{r['name']} ({r['loc']}): not on stdout")
            continue
        if lines[key] != r["verdict"]:
            errors.append(f"{r['name']}: '{r['verdict']}' in the file, '{lines[key]}' on stdout")
        if r["level"] != r["verdict"].split(":")[0].split(" ")[0]:
            errors.append(f"{r['name']}: level {r['level']}, verdict '{r['verdict']}'")
        for a in r["assuming"]:
            if a.get("kind") not in KINDS:
                errors.append(f"{r['name']}: assumption '{a.get('text')}' has kind {a.get('kind')}")
        for t in r["derived"]:
            if t in r["verdict"]:
                errors.append(f"{r['name']}: derived '{t}' is on the verdict line")
    for key in lines.keys() - in_file:
        errors.append(f"{key[1]} ({key[0]}): not in the file")
    return errors


def main():
    argv = sys.argv[1:]
    silver = "--silver" in argv
    argv = [a for a in argv if a != "--silver"]
    pork, corpus = argv[0], Path(argv[1])
    chosen = set(argv[2:]) or (set(SILVER_CASES) if silver else set())
    jobs = []
    for case in sorted(corpus.iterdir()):
        if chosen and case.name not in chosen:
            continue
        files = cc.case_files(case)
        if not files or cc.error_expectations([*files, *cc.header_files(case)]):
            continue
        extra = cc.extra_args(files)
        if silver and "--silver" not in extra:
            continue
        jobs.append((case, files, extra))
    with ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // (4 if silver else 2))) as pool:
        results = list(pool.map(lambda j: check_case(pork, *j, silver), jobs))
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
