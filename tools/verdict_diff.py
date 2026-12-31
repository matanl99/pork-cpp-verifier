#!/usr/bin/env python3
"""Compare pork's verdicts at a base commit with those of the current build.

For a change that must not move any verdict (a refactoring, a split of a
file), run both binaries on the same cases and print the lines that differ:

    tools/verdict_diff.py BASE [CASE ...] [--head PORK] [--jobs N]
                          [--silver] [--build-root DIR] [--memory-max SIZE]

BASE is any commit (master, HEAD~1, a hash). Its pork is built once per
commit from `git archive` (no worktree, so the clone's git state is not
touched). The build goes in DIR/<hash>/ (default build/verdict-base/),
with the release preset, ccache when it is on PATH, nice, and a systemd
memory cap when one can be set. A later run with the same commit reuses
it.

CASE is a corpus case (a file, or a case directory directly in corpus/),
any .cpp/.c file, or a directory of cases, whose entries are taken one by
one as tests/check_corpus.py takes corpus/'s. The default is corpus/. Each case runs as the corpus tests run it: the same
`// pork-args:`, `.trust`, `.summaries`, `.contracts.c` and `-std`
(tests/check_corpus.py's stone_command). Each binary gets the include
directory of its own tree. Cases that prove (`--silver` and similar in
their pork-args) are skipped unless --silver is given, because prover
verdicts can change with time and load.

The head binary is build/release/pork (or --head). It is not rebuilt, so
build it first. The output for each differing case is a unified diff of
the two outputs (base first): stdout, the exit status, and for a case
with `// expect-error:` its error lines.

A run fails when it times out, dies by a signal, cannot start, or exits
with 2 (pork could not run) in a case that expects no error. Such a case
is listed as FAILED with the run's stderr, whatever the other binary did,
and is never counted as agreeing.

The exit status is 2 when any case failed or no case ran, 1 when a case
differs, and 0 when every case agrees.
"""

import argparse
import concurrent.futures
import difflib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
import check_corpus  # noqa: E402


def die(message):
    """A usage error: exit 2, like a failed run (1 means "differ")."""
    print(message, file=sys.stderr)
    sys.exit(2)


def git(*args):
    return subprocess.run(["git", "-C", str(ROOT), *args], check=True, capture_output=True,
                          text=True).stdout.strip()


def capped(cmd, memory_max):
    """cmd under nice, and in a systemd scope with MemoryMax when the user
    session allows one (not in containers or CI)."""
    cmd = ["nice", "-n", "10", *cmd]
    if memory_max and shutil.which("systemd-run"):
        cap = ["systemd-run", "--user", "--scope", "-q", "-p", f"MemoryMax={memory_max}", "-p",
               "MemorySwapMax=0"]
        if subprocess.run([*cap, "true"], capture_output=True).returncode == 0:
            return [*cap, *cmd]
    return cmd


def base_pork(commit, root, jobs, memory_max):
    """The pork binary of commit, built once into root/<commit>/."""
    where = root / commit
    pork = where / "src" / "build" / "release" / "pork"
    if pork.exists():
        return pork, where / "src"
    src = where / "src"
    if not src.exists():
        where.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=where) as tmp:
            archive = Path(tmp) / "src.tar"
            with archive.open("wb") as out:
                subprocess.run(["git", "-C", str(ROOT), "archive", "--format=tar", commit], check=True,
                               stdout=out)
            unpacked = Path(tmp) / "src"
            with tarfile.open(archive) as tar:
                tar.extractall(unpacked, filter="data")
            unpacked.rename(src)
    env = dict(os.environ)
    if shutil.which("ccache"):
        env.setdefault("CMAKE_C_COMPILER_LAUNCHER", "ccache")
        env.setdefault("CMAKE_CXX_COMPILER_LAUNCHER", "ccache")
    print(f"verdict_diff: building pork at {commit[:12]} in {src}", file=sys.stderr)
    subprocess.run(capped(["cmake", "--preset", "release"], memory_max), cwd=src, env=env, check=True,
                   stdout=subprocess.DEVNULL)
    subprocess.run(capped(["cmake", "--build", "build/release", "--target", "pork", f"-j{jobs}"], memory_max),
                   cwd=src, env=env, check=True, stdout=subprocess.DEVNULL)
    return pork, src


def cases_of(paths):
    """The cases: a directory directly in corpus/ is one case; any other
    directory is a set of cases, taken entry by entry as check_corpus takes
    corpus/ (entries without a case file are left out)."""
    corpus = (ROOT / "corpus").resolve()
    out = []
    for p in paths:
        if not p.exists():
            die(f"verdict_diff: no such case {p}")
        if p.is_dir() and p.parent != corpus:
            out += [c for c in sorted(p.iterdir()) if check_corpus.case_files(c)]
        elif check_corpus.case_files(p):
            out.append(p)
        else:
            die(f"verdict_diff: {p} is no case (a .cpp or .c file, or a case directory)")
    return out


def command(pork, tree, case):
    files = check_corpus.case_files(case)
    extra = check_corpus.extra_args(files)
    cmd = check_corpus.stone_command(pork, case, files, extra)
    # Each binary reads the include directory of its own tree.
    return [f"-I{tree / 'include'}" if a.startswith("-I") and a.endswith("/include") else a for a in cmd], extra


def expects_error(case):
    files = check_corpus.case_files(case)
    if case.is_dir():
        files += check_corpus.header_files(case)
    return bool(check_corpus.error_expectations(files))


TIME = re.compile(r" in \d+(\.\d+)?\s*(ms|s)\b")


def normal(line):
    """A line without run times, which differ between any two runs, and with
    paths relative to the tree (both runs read the same files)."""
    return TIME.sub(" in <time>", line).replace(f"{ROOT}/", "")


def run(cmd, memory_max, error_case):
    """(compared lines, failure or None)."""
    try:
        r = subprocess.run(capped(cmd, memory_max), capture_output=True, text=True, timeout=600)
    except subprocess.TimeoutExpired:
        return [], "timed out after 600 s"
    except OSError as e:
        return [], f"could not start: {e}"
    if r.returncode < 0:
        return [], f"died by signal {-r.returncode}\n{r.stderr[-2000:]}"
    if r.returncode not in (0, 1, 2) or (r.returncode == 2 and not error_case):
        return [], f"exit status {r.returncode}\n{r.stderr[-2000:]}"
    # The verdicts go to stdout; a case that expects errors is compared on
    # its error lines too (clang's other diagnostics are left out).
    errors = [line for line in r.stderr.splitlines() if check_corpus.ERROR.match(line)] if error_case else []
    return [normal(line) for line in [*r.stdout.splitlines(), *errors, f"(exit status {r.returncode})"]], None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("base")
    ap.add_argument("cases", nargs="*", type=Path)
    ap.add_argument("--head", type=Path, default=ROOT / "build" / "release" / "pork")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--silver", action="store_true", help="also run cases that prove")
    ap.add_argument("--build-root", type=Path, default=ROOT / "build" / "verdict-base")
    ap.add_argument("--memory-max", default="16G", help="systemd MemoryMax per build and run ('' for none)")
    a = ap.parse_args()
    if not a.head.exists():
        die(f"verdict_diff: no head binary at {a.head}; build it first or give --head")
    try:
        commit = git("rev-parse", "--verify", "--quiet", f"{a.base}^{{commit}}")
    except subprocess.CalledProcessError:
        die(f"verdict_diff: {a.base} is not a commit here")
    base, base_tree = base_pork(commit, a.build_root.resolve(), a.jobs, a.memory_max)
    cases = cases_of([c.resolve() for c in a.cases] or [ROOT / "corpus"])

    jobs = []
    skipped = 0
    for case in cases:
        head_cmd, extra = command(a.head.resolve(), ROOT, case)
        if check_corpus.proves(extra) and not a.silver:
            skipped += 1
            continue
        base_cmd, _ = command(base, base_tree, case)
        jobs.append((case, base_cmd, head_cmd, expects_error(case)))

    def compare(job):
        case, base_cmd, head_cmd, error_case = job
        return case, run(base_cmd, a.memory_max, error_case), run(head_cmd, a.memory_max, error_case)

    differ = failed = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for case, (old, old_failure), (new, new_failure) in pool.map(compare, jobs):
            name = case.relative_to(ROOT) if case.is_relative_to(ROOT) else case
            if old_failure or new_failure:
                failed += 1
                print(f"FAILED {name}")
                for side, failure in (("base", old_failure), ("head", new_failure)):
                    if failure:
                        print(f"  {side}: " + failure.rstrip().replace("\n", "\n    "))
                continue
            if old == new:
                continue
            differ += 1
            sys.stdout.writelines(difflib.unified_diff([l + "\n" for l in old], [l + "\n" for l in new],
                                                       f"{name} (base {commit[:12]})", f"{name} (head)", n=0))
    print(f"verdict_diff: {len(jobs)} cases, {len(jobs) - differ - failed} agree, {differ} differ, "
          f"{failed} failed, {skipped} proving cases skipped (base {commit[:12]}, head {a.head})",
          file=sys.stderr)
    if not jobs:
        print("verdict_diff: no case ran", file=sys.stderr)
    return 2 if failed or not jobs else 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())
