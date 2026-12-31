"""Measure selected single-line body mutations against an existing postcondition."""
import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import tempfile


def validate(case):
    src, name, edits = Path(case["source"]).resolve(), case["function"], case["edits"]
    if not isinstance(name, str) or not name or not isinstance(edits, list) or not edits:
        raise ValueError(f"{src}: expected a function name and nonempty edits list")
    lines = src.read_text().splitlines(keepends=True)
    seen = set()
    for edit in edits:
        if not isinstance(edit, list) or len(edit) != 3:
            raise ValueError(f"{src}: invalid edit {edit!r}")
        line, before, after = edit
        if type(line) is not int or not 1 <= line <= len(lines):
            raise ValueError(f"{src}: line {line!r} outside 1..{len(lines)}")
        text = lines[line - 1].rstrip("\r\n")
        where = f"{src}:{line} ({name})"
        if (not isinstance(before, str) or not isinstance(after, str) or not before or
                before == after or any(c in before + after for c in "\r\n")):
            raise ValueError(f"{where}: invalid edit {edit!r}")
        if tuple(edit) in seen:
            raise ValueError(f"{where}: duplicate edit {edit!r}")
        seen.add(tuple(edit))
        if "PORK_" in text:
            raise ValueError(f"{where}: protected line containing PORK_: {text}")
        if before not in text:
            raise ValueError(f"{where}: {before!r} not found in line: {text}")
        if text.find(before, text.index(before) + 1) != -1:
            raise ValueError(f"{where}: {before!r} occurs multiple times in line: {text}")
    return src, lines


def mutate(lines, edit):
    line, before, after = edit
    return ''.join(lines[:line - 1] + [lines[line - 1].replace(before, after)] + lines[line:])


def classify(row, name):
    if row["level"] in ("silver", "gold", "diamond"):
        return "survived"
    if row["level"] == "not-stone":
        return "not-stone"
    reason = row["verdict"].partition("not silver (error): ")[2]
    if reason.startswith(f"postcondition of '{name}'"):
        return "postcondition"
    if reason.startswith("PORK_EQUIVALENT: different observable results"):
        return "equivalence"
    return "other-error" if reason else "undecided"


def measure(case, src, lines, args):
    name, edits = case["function"], case["edits"]
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        copy = Path(tmp) / src.name
        for index, edit in enumerate([None, *edits]):
            copy.write_text(mutate(lines, edit) if edit else ''.join(lines))
            report = Path(tmp) / f"{index}.jsonl"
            cmd = [args.pork, "--silver" if edit else "--gold", "--no-silver-cache",
                   "--silver-jobs=1", "--no-warnings", "--silver-function=" + name,
                   "--verdicts-out=" + str(report)]
            if args.trust:
                cmd.extend(["--trust", args.trust])
            cmd.extend([copy, "--", "-iquote", src.parent, *args.flags])
            proc = subprocess.run(cmd, capture_output=True, text=True)
            rows = ([r for r in map(json.loads, report.read_text().splitlines())
                     if "event" not in r and r["name"] == name] if report.exists() else [])
            if proc.returncode != 0 or len(rows) != 1:
                detail = (f"{len(rows)} matching report rows for {name}, expected one"
                          if len(rows) > 1 or proc.returncode == 0 else proc.stderr[-500:])
                if not edit:
                    raise RuntimeError(f"baseline failed for {name}: {detail}")
                results.append(dict(edit=edit, outcome="run-failed", detail=detail))
                continue
            row = rows[0]
            outcome = classify(row, name)
            if not edit:
                if outcome != "survived" or row.get("gold") not in ("proved", "nonrestricting"):
                    raise ValueError(f"expected a proved baseline with a contract for {name}: {row}")
                continue
            results.append(dict(edit=edit, outcome=outcome, detail=row["verdict"]))
    counts = Counter(r["outcome"] for r in results)
    scored = counts["postcondition"] + counts["survived"]
    return dict(function=name, source=case["source"], counts=counts,
                post_fraction=counts["postcondition"] / scored if scored else None, mutations=results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trust")
    parser.add_argument("pork")
    parser.add_argument("plan", type=Path)
    parser.add_argument("flags", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    try:
        cases = json.loads(args.plan.read_text())
        if not isinstance(cases, list) or not cases:
            raise ValueError("expected a nonempty list of cases")
        # Validate every edit first. Run against those same source snapshots.
        prepared = [(case, *validate(case)) for case in cases]
        for case, src, lines in prepared:
            print(json.dumps(measure(case, src, lines, args)), flush=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
