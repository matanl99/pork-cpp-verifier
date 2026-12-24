#!/usr/bin/env python3
"""Pork finds its contract files from where the binary is.

    check_contracts_dir.py <pork>

  - `--version` names the contracts directory in use,
  - a binary copied alone to another place still uses the directory it was
    built from,
  - a binary copied together with a contracts directory at the same relative
    place uses that copy, and proves with it,
  - a copy of the binary that has no contract files at all (a private mount
    hides the directory it was built from, where the system allows one) stops
    `--silver` with one error and no verdicts.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def contracts_line(pork):
    out = subprocess.run([pork, "--version"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        if line.startswith("contracts "):
            return line[len("contracts "):]
    return None


def main():
    pork = Path(sys.argv[1]).resolve()
    built = contracts_line(str(pork))
    check(built is not None and (Path(built) / "std.c").is_file(),
          f"--version names a directory with std.c (got {built!r})")
    if failures:
        return
    built = Path(built)
    relative = os.path.relpath(built, pork.parent)
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp).resolve()
        src = d / "a.cpp"
        src.write_text("int half(int a) { return a / 2; }\n")

        # The binary alone: the directory it was built from.
        alone = d / "alone" / "bin" / "pork"
        alone.parent.mkdir(parents=True)
        shutil.copy2(pork, alone)
        check(contracts_line(str(alone)) == str(built),
              "a binary copied alone uses the directory it was built from")

        # The binary with a contracts directory at the same relative place.
        moved = d / "moved"
        for n in range(Path(relative).parts.count("..")):
            moved = moved / f"build{n}"
        moved = moved / "pork"
        moved.parent.mkdir(parents=True)
        shutil.copy2(pork, moved)
        beside = Path(os.path.normpath(moved.parent / relative))
        shutil.copytree(built, beside)
        check(contracts_line(str(moved)) == str(beside),
              f"a binary moved with its contracts uses the copy ({contracts_line(str(moved))!r}, expected {str(beside)!r})")
        if shutil.which("cbmc"):
            p = subprocess.run([str(moved), "--silver", "--no-silver-cache", "--color=never", "--progress=no",
                                str(src), "--", "-std=c++23"], capture_output=True, text=True)
            check("half: silver" in p.stdout, f"the moved binary proves with its copy: {p.stdout!r} {p.stderr!r}")

        # No contract files anywhere: one error, exit 2, no verdicts. The
        # built-in directory is hidden by an empty mount in a private
        # namespace; where the system does not allow that, this part is skipped.
        probe = subprocess.run(["unshare", "-rm", "true"], capture_output=True) if shutil.which("unshare") else None
        if probe is not None and probe.returncode == 0:
            empty = d / "empty"
            empty.mkdir()
            script = (f'mount --bind "{empty}" "{built}" && exec "{alone}" --silver --color=never --progress=no '
                      f'"{src}" -- -std=c++23')
            p = subprocess.run(["unshare", "-rm", "sh", "-c", script], capture_output=True, text=True)
            check(p.returncode == 2, f"no contract files: exit 2 (got {p.returncode}, {p.stderr!r})")
            check("the contract files (std.c) are not in" in p.stderr, f"no contract files: the error says so: {p.stderr!r}")
            check("half" not in p.stdout, f"no contract files: no verdicts: {p.stdout!r}")
        else:
            print("skipped: no private mount namespace here, the missing-directory error is not run")


if __name__ == "__main__":
    main()
    if failures:
        for f in failures:
            print("FAIL:", f)
        sys.exit(1)
    print("ok")
