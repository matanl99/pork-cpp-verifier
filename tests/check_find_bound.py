"""Only suggest conditions supported by a witness and a real Silver proof."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
pork = Path(sys.argv[1]).resolve()
cbmc = shutil.which("cbmc")
if not cbmc:
    sys.exit(77)

ops = dict(add="+", sub="-", mul="*", div="/", rem="%")
source = "#include <pork/annotations.hpp>\n"
for name, op in ops.items():
    pre = "PORK_PRE(y > 0);" if op in "/%" else ""
    source += f"unsigned {name}(unsigned x, unsigned y) {{ {pre} return x {op} y; }}\n"
source += """
int small(int x) { return x; }
bool flag(bool x) { return x; }
int empty(int x) { PORK_PRE(x > 1024); return x; }
unsigned hidden(unsigned x) { return 100u / (x - 7u); }
int broken(int x) { return 100 / x; }
int full(int x) { return x; }
"""

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src, report, calls = d/"test.cpp", d/"verdicts", d/"calls"
    src.write_text(source)
    shim = d/"cbmc"
    # Delay the original safety queries and one first candidate. Every witness,
    # candidate proof and counterexample is checked by the installed CBMC.
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && grep -Eq ' f_(add|sub|mul|div|rem|small|flag|empty|hidden|wide|later|mid|Bag__read_size|Bag__edit_size)_.*__entry[(]' "$1" &&
   ! grep -Eq '^#define (PORK_TRY_PRE|PORK_REACH_)' "$1"; then
    echo timeout >> "$LOG"
    exec sleep 15
fi
if [ -f "$1" ] && grep -q " f_mid_.*__entry(" "$1" && grep -q "^#define PORK_TRY_PRE .*65536" "$1"; then
    exec sleep 15
fi
if [ -f "$1" ] && grep -q " f_small_.*__entry(" "$1" && grep -q "^#define PORK_TRY_PRE .*1024" "$1"; then
    echo retry >> "$LOG"
    exec sleep 15
fi
if [ -f "$1" ] && grep -q '^#define PORK_TRY_PRE' "$1"; then echo check >> "$LOG"; fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], REAL_CBMC=cbmc, LOG=str(calls))

    def run(environment, *flags):
        if "--silver-auto" not in flags:
            flags = ("--silver-auto=false", *flags)
        cmd = [pork, "--silver", "--silver-eva=false", "--silver-hunt=0", "--silver-jobs=3",
               "--silver-timeout=2", "--silver-cache="+str(d/"cache"), "--verdicts-out="+str(report),
               *flags, src, "--", "-std=c++23", "-I"+str(root/"include")]
        p = subprocess.run(cmd, env=environment, capture_output=True, text=True, timeout=90, check=True)
        print(p.stdout, p.stderr, flush=True)
        return {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}

    plain = run(env)
    assert all("PORK_PROVED_FOR" not in row["verdict"] for row in plain.values())
    assert all("bound search" not in row["verdict"] for row in plain.values())
    rows = run(env, "--silver-find-bound")
    assert "bound search skipped: no eligible integer expression" in rows["flag"]["verdict"]
    assert "bound search inconclusive, tried x >= -1024 && x <= 1024, x >= -16 && x <= 16" in rows["empty"]["verdict"]
    assert "bound search" not in rows["hidden"]["verdict"]
    log = calls.read_text()
    # The preset enables diagnostics even with a manually selected solver.
    selected = "--silver-solver=" + ("cadical" if shutil.which("cadical") else "minisat")
    assert run(env, "--silver-auto", selected) == rows
    assert run(env, "--silver-auto", selected, "--silver-find-bound=false") == run(env)
    assert "check" in log and "retry" in log
    assert run(env, "--silver-find-bound") == rows
    assert calls.read_text() == log, calls.read_text()[len(log):]
    for name in (*ops, "small"):
        row = rows[name]
        assert row["no_answer"] and not row["proved_for"] and row["level"] == plain[name]["level"]
        cond = re.search(r"with PORK_PROVED_FOR\((.*?)\) the Silver proof holds", row["verdict"])[1]
        if name in ops:
            assert f"x {ops[name]} y" in cond, cond
            assert cond.endswith(" <= 16384"), cond
        else:
            assert cond == "x >= -16 && x <= 16"
        pos = source.index("return", source.index(" "+name+"("))
        source = source[:pos] + f"PORK_PROVED_FOR({cond}); " + source[pos:]
    for name in ("empty", "broken", "full"):
        assert "PORK_PROVED_FOR" not in rows[name]["verdict"]
    assert "division by zero" in rows["broken"]["verdict"]
    assert plain["hidden"]["no_answer"]
    assert not rows["hidden"]["no_answer"] and not rows["hidden"]["proved_for"]
    assert "not silver (error): division by zero" in rows["hidden"]["verdict"]
    src.write_text(source)
    pasted = run(os.environ, "--no-silver-cache")
    for name in (*ops, "small"):
        assert pasted[name]["level"] == "silver", name

    # Keep widening within the original budget. A later counterexample
    # takes precedence over any smaller successful probe.
    src.write_text("""
int wide(int x) { return x; }
unsigned mid(unsigned x) { return x; }
unsigned later(unsigned x) { return 100u / (x - 3000u); }
""")
    widened = run(env, "--silver-find-bound")
    assert "PORK_PROVED_FOR(x >= -16777216 && x <= 16777216)" in widened["wide"]["verdict"]
    assert "PORK_PROVED_FOR(x <= 16384)" in widened["mid"]["verdict"]
    assert "larger range unconfirmed for x <= 65536" in widened["mid"]["verdict"]
    assert "division by zero" in widened["later"]["verdict"]
    assert not widened["later"]["no_answer"] and "PORK_PROVED_FOR" not in widened["later"]["verdict"]

    # Only the unbounded attempt times out. CBMC checks the receiver
    # condition in both the witness and the safety harness.
    src.write_text("""
#include <vector>
struct Bag {
  std::vector<int> items;
  bool read_size() const { return items.empty(); }
  bool edit_size() { return items.empty(); }
};
""")
    methods = run(env, "--silver-find-bound", "--vector-bound=6")
    for name in ("Bag::read_size", "Bag::edit_size"):
        row = methods[name]
        assert row["no_answer"] and not row["proved_for"], row
        assert "PORK_PROVED_FOR(this->items.size() <= 4)" in row["verdict"], row
        assert "up to 6 elements" in row["verdict"], row
