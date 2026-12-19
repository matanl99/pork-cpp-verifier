#!/usr/bin/env python3
"""Compare a run of tests/check_exhaustive.py with a reviewed baseline.

Both files are what check_exhaustive.py --results-out writes: a header with
the tool versions and limits, then per function its file, name, category,
whether the reference breaks the contract, and pork's verdict with its
assumptions. This test is about the proving power, not soundness (that is
check_exhaustive.py: a FALSE-ACCEPT fails there whatever the baseline says).

Per function, the earlier and the new outcome:

  REGRESSED   ok or caught before, now timeout, unsupported, imprecise,
              callee, not-stone, missing; or present before and missing
              now (fails the test)
  FALSE-ACCEPT in the new run (fails the test, as in check_exhaustive.py)
  improved    the other way (shown, never hides a regression elsewhere)
  changed     another change of category, or the same category with other
              assumptions (shown for review, does not fail)
  same        no change

A timeout is a proof that did not come, not a false acceptance. With
--rerun PORK a function that regressed to a timeout runs once more under
the same conditions (pork --silver-function, no cache, one job); both
outcomes are shown, and it counts as a regression only when both are.

The baseline is updated by hand after review (write it with
check_exhaustive.py --results-out and copy it over).

Usage:
  check_exhaustive_baseline.py <baseline> <results> [--rerun PORK --files DIR]
                               [--simulate NAME=CATEGORY]... [--drop NAME]...
--simulate replaces the new category of NAME, --drop takes NAME out of the
new results (the self tests).
Status 1 on a regression or a FALSE-ACCEPT.
"""

import argparse
import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
KEPT = {"ok", "caught"}
LOST = {"timeout", "unsupported", "imprecise", "callee", "not-stone", "missing"}


def load(path):
    header, rows = [], {}
    for line in Path(path).read_text().splitlines():
        if line.startswith("#"):
            header.append(line)
            continue
        if not line.strip():
            continue
        parts = line.split("\t")
        while len(parts) < 5:
            parts.append("")
        f, name, cat, violated, detail = parts[:5]
        rows[(f, name)] = {"category": cat, "violated": violated == "1", "detail": detail}
    return header, rows


def assumptions(detail):
    i = detail.find("assuming ")
    return detail[i + len("assuming "):] if i >= 0 else ""


def rerun(pork, files_dir, key, violated):
    spec = importlib.util.spec_from_file_location("check_exhaustive", HERE / "check_exhaustive.py")
    ce = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ce)
    path = Path(files_dir) / key[0]
    verdicts, _ = ce.pork_verdicts(pork, path, None, [key[1]])
    level, detail = verdicts.get(key[1], ("missing", "no verdict"))
    cat = "missing" if level == "missing" else ce.category(level, detail, violated)
    return cat, detail


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("baseline")
    ap.add_argument("results")
    ap.add_argument("--rerun")
    ap.add_argument("--files", default=str(HERE / "exhaustive"))
    ap.add_argument("--simulate", action="append", default=[])
    ap.add_argument("--drop", action="append", default=[])
    args = ap.parse_args()

    base_header, base = load(args.baseline)
    new_header, new = load(args.results)
    for s in args.simulate:
        name, _, cat = s.partition("=")
        keys = [k for k in new if k[1] == name]
        if not keys:
            print(f"ERROR --simulate {s}: no function {name} in the results")
            return 1
        for k in keys:
            new[k] = dict(new[k], category=cat, detail=new[k]["detail"] + " (simulated)")
    for name in args.drop:
        for k in [k for k in new if k[1] == name]:
            del new[k]
    print("baseline: " + " ".join(h.lstrip("# ") for h in base_header[:1]))
    print("new:      " + " ".join(h.lstrip("# ") for h in new_header[:1]))

    failed = False
    counts = {}
    for key in sorted(set(base) | set(new)):
        b = base.get(key)
        n = new.get(key)
        before = b["category"] if b else "absent"
        after = n["category"] if n else "missing"
        if after == "FALSE-ACCEPT":
            kind = "FALSE-ACCEPT"
        elif b is not None and n is None:
            kind = "REGRESSED"
        elif before in KEPT and after in LOST:
            kind = "REGRESSED"
        elif before in LOST and after in KEPT:
            kind = "improved"
        elif before != after:
            kind = "changed"
        elif b and n and assumptions(b["detail"]) != assumptions(n["detail"]):
            kind = "changed"
        else:
            kind = "same"
        line = f"{kind:12} {key[0]} {key[1]}: {before} -> {after}"
        if kind == "REGRESSED" and after == "timeout" and args.rerun:
            again, detail = rerun(args.rerun, args.files, key, n["violated"])
            line += f"; again: {again} ({detail})"
            if again in KEPT:
                kind = "timing"
                line = f"{kind:12}" + line[12:]
        counts[kind] = counts.get(kind, 0) + 1
        print(line)
        if kind in ("changed", "REGRESSED", "improved") and b and n:
            if assumptions(b["detail"]) != assumptions(n["detail"]):
                print(f"  assumptions before: {assumptions(b['detail']) or '(none)'}")
                print(f"  assumptions now:    {assumptions(n['detail']) or '(none)'}")
        if kind in ("REGRESSED", "FALSE-ACCEPT"):
            failed = True
    print("summary: " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
