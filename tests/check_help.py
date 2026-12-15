#!/usr/bin/env python3
"""The help entries (docs/help/HLP-*.md) against what pork writes.

    check_help.py <pork> <repo> <case> ... [--all] [--without-case HLP-n ...]

A quote `note: …` is a note on stderr (`a.cpp:3:5: note: … [HLP-X]`): it is
checked against the notes the cases give that name the entry.
A case is a corpus file whose functions carry a line `// help: HLP-X` (the
verdict names the entry, ` [… HLP-X …]` last on the line), `// help: HLP-X
(not named)` (the entry quotes the verdict, but the line names no entry) or
`// help: none` (no entry). It checks that
  - each marked function's line names the entry, or none, as marked,
  - each verdict an entry quotes under "When you see it" (`not-stone: …`,
    `not bronze: …`, `not silver: …`; `…` stands for any text) is on the
    line of a function marked for that entry,
  - with --all: each entry has such a function, except those given with
    --without-case (a verdict no case gives for certain, such as a timeout).
The runs are the corpus test's own commands (pork_cache).
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as cc  # noqa: E402

MARK = re.compile(r"^\s*// help: (none|HLP-[A-Z-]+-\d+)( \(not named\))?\s*$")
LINE = re.compile(r"^(.*?):(\d+):(\d+): (.+?): (.*)$")
NAMED = re.compile(r" \[(HLP-[A-Z0-9-]+(?:, HLP-[A-Z0-9-]+)*)\]$")
VERDICT = ("not-stone: ", "not bronze: ", "not silver: ", "note: ")
NOTE = re.compile(r"^(.*?):(\d+):(\d+): note: (.+ \[(HLP-[A-Z0-9-]+)\])$")


def quotes(entry):
    """The verdicts quoted under "When you see it", as lists of pieces."""
    text = entry.read_text()
    start = text.find("**When you see it")
    end = text.find("**Why:**", start)
    if start < 0 or end < 0:
        return None
    section = re.sub(r"\s*\n\s*", " ", text[start:end])
    out = []
    for q in re.findall(r"`([^`]+)`", section):
        if q.startswith(VERDICT):
            out.append([p.strip() for p in q.split("…") if p.strip()])
    return out


def marks(case):
    """[(function line, entry or None, named)] from the `// help:` lines."""
    lines = case.read_text().splitlines()
    out = []
    for i, line in enumerate(lines):
        if not (m := MARK.match(line)):
            continue
        j = i + 1
        while j < len(lines) and (lines[j].strip().startswith("//") or not lines[j].strip()):
            j += 1
        entry = None if m.group(1) == "none" else m.group(1)
        out.append((j + 1, entry, entry is not None and not m.group(2)))
    return out


def has_pieces(line, pieces):
    at = 0
    for p in pieces:
        at = line.find(p, at)
        if at < 0:
            return False
        at += len(p)
    return True


def main():
    args = sys.argv[1:]
    want_all = "--all" in args
    args = [a for a in args if a != "--all"]
    without = set()
    while "--without-case" in args:
        i = args.index("--without-case")
        without.add(args[i + 1])
        del args[i : i + 2]
    pork, repo, cases = Path(args[0]), Path(args[1]), [Path(a) for a in args[2:]]

    entries = {e.stem: e for e in sorted((repo / "docs" / "help").glob("HLP-*.md"))}
    failures = []
    lines_for = {}  # entry -> the verdict lines of the functions marked for it
    notes_for = {}  # entry -> the notes that name it
    for case in cases:
        files = cc.case_files(case)
        extra = cc.extra_args(files)
        cmd = cc.stone_command(pork, case, files, cc.with_silver_level(extra))
        if "--silver" in extra:
            cmd = [*cc.memory_cap(), *cmd]
        proc = cc.pork_cache.run(cmd)
        for line in proc.stderr.splitlines():
            if m := NOTE.match(line):
                notes_for.setdefault(m.group(5), []).append("note: " + m.group(4))
        by_line = {}
        for line in proc.stdout.splitlines():
            if (m := LINE.match(line)) and Path(m.group(1)).resolve() == case.resolve():
                # an entry quotes `not silver: …` without the kind (SLV-149)
                by_line[int(m.group(2))] = cc.NOT_SILVER_KIND.sub("not silver: ", line)
        for at, entry, named in marks(case):
            line = by_line.get(at)
            if line is None:
                failures.append(f"{case.name}:{at}: no verdict on this line")
                continue
            got = NAMED.search(line)
            ids = got.group(1).split(", ") if got else []
            if entry is not None and entry not in entries:
                failures.append(f"{case.name}:{at}: no entry {entry} in docs/help")
            if named and entry not in ids:
                failures.append(f"{case.name}:{at}: expected [{entry}] last on the line: {line}")
            if not named and ids:
                failures.append(f"{case.name}:{at}: expected no entry: {line}")
            if entry is not None:
                lines_for.setdefault(entry, []).append(line)

    for name, path in entries.items():
        qs = quotes(path)
        if qs is None:
            failures.append(f"{path.name}: no \"When you see it\" section")
            continue
        if name not in lines_for and name not in notes_for:
            if want_all and name not in without:
                failures.append(f"{path.name}: no case is marked `// help: {name}`")
            continue
        for q in qs:
            where = notes_for.get(name, []) if q[0].startswith("note: ") else lines_for.get(name, [])
            if not any(has_pieces(line, q) for line in where):
                failures.append(f"{path.name}: the quote `{' … '.join(q)}` is on no line marked for it")

    for f in failures:
        print("FAIL", f)
    print(f"help entries: {len(entries)}, cases: {len(cases)}, failures: {len(failures)}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
