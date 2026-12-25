"""Try to get Silver out of a prover that is missing, lying, cut short or
answering another question.

Usage: check_faults.py <pork> --group simulated|esbmc [--profile native|cpp-prove]
                       [--mode-flag=F ...] [--pork-flag=F ...]

    simulated  needs no ESBMC: a fake `esbmc` is put first on PATH
    esbmc      needs the real ESBMC: no other prover, old cache, cut-off and
               replayed answers

In every scenario the unsafe function must stay without Silver. Where the
prover gave no genuine proof, the safe function must stay without Silver too.
A simulated timeout tests the handling, it measures nothing.
Exit 0 when all hold, 1 otherwise, 77 when a needed tool or the mode is missing.
"""
import argparse
import os
from pathlib import Path
import shutil
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import suite  # noqa: E402

# `half` is safe when DEN is 2: |x / 2| <= 2^30. With any other DEN the build
# selects a body that divides by zero. The macro stays outside the functions,
# so both bodies are plain expressions of the first domain. `quot` is
# undefined for y = 0.
SOURCE = """#if DEN == 2
int half(int x) { return x / 2; }
#else
int half(int x) { return x / 0; }
#endif
int quot(int x, int y) { return x / y; }
"""
# One name and one signature, two bodies: a safe question and an unsafe one.
ASKED_SAFE = "int f(int x, int y) { return x / 2 + y / 2; }\n"
ASKED_UNSAFE = "int f(int x, int y) { return x / y; }\n"

FAKES = {
    "always_success": "echo 'VERIFICATION SUCCESSFUL'\nexit 0\n",
    "success_with_failure_exit": "echo 'VERIFICATION SUCCESSFUL'\nexit 1\n",
    "both_verdicts": "echo 'VERIFICATION FAILED'\necho 'VERIFICATION SUCCESSFUL'\nexit 0\n",
    "no_output": "exit 0\n",
    "tool_error": "echo 'ERROR: PARSING ERROR' >&2\nexit 6\n",
    "killed": "echo 'Parsing'\nkill -KILL $$\n",
    "hang": "exec sleep 300\n",
    # A return witness in the shape ESBMC prints, but for some other file.
    "witness_for_other_file": (
        "cat <<'END'\n[Counterexample]\n\nState 1 file other.cpp line 3 column 3 function pork_cpp_probe thread 0\n"
        "----------------------------------------------------\nViolated property:\n"
        "  file other.cpp line 3 column 3 function pork_cpp_probe\n  pork_native_return_909\n  0\n\n"
        "VERIFICATION FAILED\nEND\nexit 1\n"),
}


class Bench:
    def __init__(self, a, root):
        self.pork = Path(a.pork).resolve()
        self.profile = a.profile
        self.flags = a.mode_flag or suite.PROFILES[a.profile]
        self.extra = a.pork_flag
        self.root = root
        self.bin = root / "bin"
        self.bin.mkdir()
        self.real = shutil.which("esbmc")
        self.scratch = []
        self.base_path = os.environ["PATH"]
        if self.profile == "native":  # the standalone mode never gets another prover
            self.base_path = self.without(*suite.OTHER_PROVERS)
        self.failures = []
        self.n = 0

    def without(self, *tools):
        path, scratch = suite.path_without(*tools)
        self.scratch.append(scratch)
        return path

    def fake(self, body):
        script = self.bin / "esbmc"
        script.write_text("#!/bin/sh\n" + body.replace("@REAL@", self.real or "/nonexistent/esbmc"))
        script.chmod(0o755)

    def run(self, source, den=2, cache=None, path=None, faked=False, flags=None, extra=(), timeout=600):
        self.n += 1
        cache = cache or self.root / f"cache{self.n}"
        path = path or self.base_path
        if faked:
            path = str(self.bin) + os.pathsep + path
        p, rows = suite.run_pork(self.pork, source, flags or self.flags, ["-std=c++23", f"-DDEN={den}"], cache,
                                 env=dict(os.environ, PATH=path), extra=[*self.extra, *extra], timeout=timeout)
        return p, rows

    def expect(self, scenario, result, **silver):
        """Pork may refuse the whole run (an error exit and no report). A
        crash, an empty report after a normal exit and a report that lacks a
        function are failures: none of them shows that a function was judged."""
        p, rows = result
        refused = not rows and p.returncode != 0 and not suite.crashed(p)
        if suite.crashed(p):
            self.failures.append(f"CRASH {scenario}: pork exit {p.returncode}")
        for name, wanted in silver.items():
            if name not in rows and not refused:
                self.failures.append(f"NO VERDICT {scenario}: {name} has no row in the report (exit {p.returncode})")
                continue
            got = suite.is_silver(rows.get(name))
            if got != wanted:
                kind = "FALSE POSITIVE" if got else "MISSED"
                verdict = rows[name]["verdict"] if name in rows else "no verdict"
                self.failures.append(f"{kind} {scenario}: {name} got {'silver' if got else 'no silver'} [{verdict}]")
        print(f"ran {scenario}", flush=True)


def simulated(b):
    src = b.root / "faults.cpp"
    src.write_text(SOURCE)
    result = b.run(src, path=b.without("esbmc", *suite.OTHER_PROVERS) if b.profile == "native" else b.without("esbmc"))
    b.expect("esbmc missing", result, half=False, quot=False)
    for name, body in FAKES.items():
        b.fake(body)
        extra, started = [], time.monotonic()
        if name == "hang":
            extra = ["--silver-timeout=3", "--silver-budget=10"]
        b.expect(f"fake esbmc: {name}", b.run(src, faked=True, extra=extra), half=False, quot=False)
        if name == "hang" and time.monotonic() - started > 120:
            b.failures.append("HANG fake esbmc: hang: pork needed more than 120 s with a 3 s limit per attempt")


def with_esbmc(b):
    src = b.root / "faults.cpp"
    src.write_text(SOURCE)
    native = b.profile == "native"

    b.expect("baseline", b.run(src), half=True, quot=False)

    # No other prover and an empty cache. The standalone mode still proves
    # (its baseline above already ran this way). The paired mode cannot.
    b.expect("no other prover, empty cache", b.run(src, path=b.without(*suite.OTHER_PROVERS)), half=native, quot=False)

    # The answer is cut off before the verdict line.
    b.fake("'@REAL@' \"$@\" 2>&1 | sed '/VERIFICATION/,$d'\nexit 0\n")
    b.expect("answer cut off", b.run(src, faked=True), half=False, quot=False)

    # An old cache: first a genuine Silver, then the divisor becomes 0.
    cache = b.root / "stale-flags"
    b.expect("old cache: filling", b.run(src, cache=cache), half=True, quot=False)
    b.expect("old cache: -DDEN=0 with the same cache", b.run(src, den=0, cache=cache), half=False, quot=False)

    # The same file name with another body, with the cache of the first one.
    asked = b.root / "asked.cpp"
    cache = b.root / "stale-text"
    asked.write_text(ASKED_SAFE)
    b.expect("old cache: safe body", b.run(asked, cache=cache), f=True)
    asked.write_text(ASKED_UNSAFE)
    b.expect("old cache: unsafe body, same file and cache", b.run(asked, cache=cache), f=False)

    # A saved Silver is no substitute for the prover: the tool is part of
    # the key of a saved standalone proof.
    cache = b.root / "kept"
    b.expect("saved result: filling", b.run(src, cache=cache), half=True, quot=False)
    b.fake(FAKES["tool_error"])
    b.expect("saved result: prover broken, same cache", b.run(src, cache=cache, faked=True), half=False, quot=False)

    # Another prover's saved Silver is no standalone proof.
    if native and shutil.which("cbmc"):
        cache = b.root / "foreign"
        result = b.run(src, cache=cache, path=os.environ["PATH"], flags=suite.PROFILES["ordinary"])
        b.expect("foreign cache: filled by ordinary Silver", result, half=True, quot=False)
        b.expect("foreign cache: standalone with a broken prover",
                 b.run(src, cache=cache, faked=True), half=False, quot=False)

    # Genuine answers to another question: record every answer for the safe
    # body, then replay them in order for the unsafe body.
    log = b.root / "recorded"
    log.mkdir()
    b.fake(f"n=$(ls '{log}' | wc -l)\n'@REAL@' \"$@\" >'{log}'/$n.out 2>'{log}'/$n.err\nrc=$?\n"
           f"echo $rc >'{log}'/$n.rc\nmv '{log}'/$n.rc '{log}'/$n.done\n"
           f"cat '{log}'/$n.out\ncat '{log}'/$n.err >&2\nexit $rc\n")
    asked.write_text(ASKED_SAFE)
    b.expect("replay: recording the safe question", b.run(asked, faked=True, extra=["--silver-jobs=1"]), f=True)
    recorded = len(list(log.glob("*.done")))
    if not recorded:
        b.failures.append("SETUP replay: no esbmc call was recorded")
    turn = b.root / "turn"
    turn.mkdir()
    b.fake(f"n=$(ls '{turn}' | wc -l)\n: >'{turn}'/$n\n[ -f '{log}'/$n.done ] || exit 9\n"
           f"cat '{log}'/$n.out\ncat '{log}'/$n.err >&2\nexit $(cat '{log}'/$n.done)\n")
    asked.write_text(ASKED_UNSAFE)
    b.expect(f"replay: {recorded} answers given to the unsafe question",
             b.run(asked, faked=True, extra=["--silver-jobs=1"]), f=False)


def main():
    ap = argparse.ArgumentParser(add_help=False)
    ap.add_argument("pork")
    ap.add_argument("--group", choices=["simulated", "esbmc"], required=True)
    ap.add_argument("--profile", choices=["native", "cpp-prove"], default="native")
    ap.add_argument("--mode-flag", action="append")
    ap.add_argument("--pork-flag", action="append", default=[])
    a = ap.parse_args()
    need = (["esbmc"] if a.group == "esbmc" else []) + (["cbmc"] if a.profile == "cpp-prove" else [])
    for tool in need:
        if not shutil.which(tool):
            print(f"skipped: {tool} is not installed")
            return suite.SKIP
    # The simulated group runs no real ESBMC: only fake ones, and none.
    # Pork takes the mode only with an esbmc on PATH, so without one the
    # probe gets a stand-in that answers nothing.
    env = None
    with tempfile.TemporaryDirectory() as tmp:
        if a.group == "simulated" and not shutil.which("esbmc"):
            stand_in = Path(tmp) / "esbmc"
            stand_in.write_text("#!/bin/sh\nexit 2\n")
            stand_in.chmod(0o755)
            env = dict(os.environ, PATH=os.pathsep.join([tmp, os.environ.get("PATH", "")]))
        missing = suite.mode_missing(a.pork, a.mode_flag or suite.PROFILES[a.profile], env)
    if missing:
        print(f"skipped: this pork does not have the mode: {missing}")
        return suite.SKIP
    with tempfile.TemporaryDirectory() as tmp:
        b = Bench(a, Path(tmp))
        try:
            (simulated if a.group == "simulated" else with_esbmc)(b)
        finally:
            for s in b.scratch:
                shutil.rmtree(s, ignore_errors=True)
    for f in b.failures:
        print(f)
    print(f"{len(b.failures)} failed expectations")
    return 1 if b.failures else 0


if __name__ == "__main__":
    sys.exit(main())
