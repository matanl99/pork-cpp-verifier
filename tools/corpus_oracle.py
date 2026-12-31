#!/usr/bin/env python3
"""Save and compare verdicts from the non-proving corpus in separate checkouts."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import difflib
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import verdict_diff  # noqa: E402

CORPUS = verdict_diff.ROOT / "corpus"
VERSION = 1


def write_snapshot(path, cases):
    # A failed run leaves any previous snapshot at this path intact.
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        pending = Path(tmp) / path.name
        pending.write_text(json.dumps({"version": VERSION, "cases": cases}, indent=2) + "\n",
                           encoding="utf-8")
        pending.replace(path)


def capture(args):
    if not args.pork.is_file():
        raise ValueError(f"no pork binary at {args.pork}; build it first or give --pork")
    if args.jobs < 1:
        raise ValueError("--jobs must be positive")
    if any(Path(name).name != name or name == ".." for name in args.only):
        raise ValueError("--only takes case names relative to corpus/")

    selected = verdict_diff.cases_of([CORPUS / name for name in sorted(set(args.only))] or [CORPUS])
    tasks = []
    for case in selected:
        cmd, extra = verdict_diff.command(args.pork.resolve(), verdict_diff.ROOT, case)
        if not verdict_diff.check_corpus.proves(extra):
            tasks.append((case.name, cmd, verdict_diff.expects_error(case)))

    if not tasks:
        raise ValueError("no non-proving cases selected")

    def record(task):
        name, cmd, expects_error = task
        lines, failure = verdict_diff.run(cmd, args.memory_max, expects_error)
        return name, lines, failure

    cases = {}
    failed = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        for name, lines, failure in pool.map(record, tasks):
            if failure:
                failed += 1
                print(f"FAILED {name}: {failure}", file=sys.stderr)
            else:
                cases[name] = lines
    if failed:
        raise ValueError(f"{failed} of {len(tasks)} cases failed")
    write_snapshot(args.output, cases)
    print(f"Saved {len(cases)} cases to {args.output} ({len(selected) - len(tasks)} proving cases skipped)")
    return 0


def read_snapshot(path):
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict) or data.get("version") != VERSION:
        raise ValueError(f"{path}: unsupported corpus snapshot format")
    cases = data.get("cases")
    if not isinstance(cases, dict) or not cases or not all(
        name and Path(name).name == name and name != ".."
        and isinstance(lines, list) and lines and all(isinstance(line, str) for line in lines)
        for name, lines in cases.items()
    ):
        raise ValueError(f"{path}: invalid corpus snapshot cases")
    return cases


def compare(args):
    base = read_snapshot(args.base)
    patch = read_snapshot(args.patch)
    differences = 0
    for name in sorted(base.keys() | patch.keys()):
        old, new = base.get(name, []), patch.get(name, [])
        if old == new:
            continue
        differences += 1
        sys.stdout.writelines(difflib.unified_diff(
            [line + "\n" for line in old], [line + "\n" for line in new],
            f"{name} (base)" if name in base else "/dev/null",
            f"{name} (patch)" if name in patch else "/dev/null", n=0,
        ))
    print(f"{differences} of {len(base.keys() | patch.keys())} cases differ", file=sys.stderr)
    return 1 if differences else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    save = sub.add_parser("snapshot", help="run pork in this checkout and save its verdicts")
    save.add_argument("output", type=Path)
    save.add_argument("--pork", type=Path, default=verdict_diff.ROOT / "build" / "release" / "pork")
    save.add_argument("--only", nargs="+", default=[], metavar="CASE", help="case names under corpus/")
    save.add_argument("--jobs", type=int, default=2)
    save.add_argument("--memory-max", default="12G", help="systemd MemoryMax per run ('' for none)")
    save.set_defaults(run=capture)
    diff = sub.add_parser("compare", help="show changed, added and removed case verdicts")
    diff.add_argument("base", type=Path)
    diff.add_argument("patch", type=Path)
    diff.set_defaults(run=compare)
    args = parser.parse_args()
    try:
        return args.run(args)
    except (OSError, ValueError) as error:
        print(f"corpus_oracle: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
