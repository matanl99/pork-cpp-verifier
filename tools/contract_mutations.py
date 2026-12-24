"""Measure selected single-line body mutations against an existing postcondition."""
import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import tempfile


def mutate(lines, edit):
    line, before, after = edit
    if not 1 <= line <= len(lines) or not before or before == after or '\n' in before + after:
        raise ValueError(f"invalid edit {edit}")
    text = lines[line - 1]
    if text.count(before) != 1 or "PORK_" in text:
        raise ValueError(f"ambiguous or protected line for {edit}")
    return ''.join(lines[:line - 1] + [text.replace(before, after)] + lines[line:])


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


def measure(case, args):
    src, name = Path(case["source"]).resolve(), case["function"]
    lines = src.read_text().splitlines(keepends=True)
    edits = case["edits"]
    if len(set(map(tuple, edits))) != len(edits):
        raise ValueError(f"duplicate edits for {name}")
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
                     if r["name"] == name] if report.exists() else [])
            if proc.returncode != 0 or len(rows) != 1:
                if not edit:
                    raise RuntimeError(f"baseline failed for {name}: {proc.stderr[-500:]}")
                results.append(dict(edit=edit, outcome="run-failed", detail=proc.stderr[-500:]))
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
    for case in json.loads(args.plan.read_text()):
        print(json.dumps(measure(case, args)), flush=True)


if __name__ == "__main__":
    main()
