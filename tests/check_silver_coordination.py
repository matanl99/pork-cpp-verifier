"""Cross-unit induction, one-element witnesses and proof domains in a race."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

real = shutil.which("cbmc")
if not real:
    sys.exit(77)
pork = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "input.cpp"
    report = d / "verdicts"
    log = d / "calls"
    cache = d / "cache"
    shim = d / "cbmc"
    shim.write_text(r"""#!/bin/sh
if [ -f "$1" ]; then
    case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
    if grep -q '^#define PORK_SINGLE_INPUT ' "$1"; then echo witness >>"$LOG"; fi
    if grep -q '^#define PORK_APPLY_PROOF_BOUND' "$1"; then
        echo restricted >>"$LOG"
    elif [ "$SLOW" = yes ] && grep -q ' f_limited_.*__entry(' "$1" && ! grep -q '^#define PORK_REACH_' "$1"; then
        echo delayed >>"$LOG"
        # The full query must consume its CPU allowance before the retry's
        # wall clock expires, leaving time for the restricted proof.
        exec "$PYTHON" -I -c '
import time
end = time.monotonic() + 15
while time.monotonic() < end:
    pass'
    fi
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)

    def run(files, *flags, slow=False):
        log.write_text("")
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-racers=minisat", "--silver-hunt=0", "--silver-eva=false",
                "--silver-fuzz-reach=false", "--silver-cache="+str(cache), "--verdicts-out="+str(report),
                *flags, *files, "--", "-std=c++23", "-I"+str(root/"include")]
        env = dict(os.environ, PATH=tmp+os.pathsep+os.environ["PATH"], LOG=str(log),
                   REAL_CBMC=real, PYTHON=sys.executable, SLOW="yes" if slow else "no")
        p = subprocess.run(args, env=env, text=True, capture_output=True, timeout=50)
        print(p.stderr, flush=True)
        assert p.returncode == 0, p
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        return rows, p.stderr

    src.write_text("""
#include <pork/annotations.hpp>
unsigned limited(unsigned x, unsigned y) {
    PORK_PRE(x < 1000000);
    PORK_PROVED_FOR(x <= 4000 && y <= 4000 && x * y <= 160000);
    return x;
}
int broken(int x) { PORK_PROVED_FOR(x > 0); return 5 / x; }
""")
    rows, trace = run([src], "--silver-first-timeout=1", "--silver-timeout=10",
                      "--silver-retry-timeout=6", slow=True)
    assert rows["limited"]["level"] == "silver" and rows["limited"]["proved_for"], rows
    assert "limited stage=2" in trace and "restricted" in log.read_text()
    assert "(error)" in rows["broken"]["verdict"] and "broken stage=2" not in trace
    rows, _ = run([src], "--no-silver-cache")
    assert rows["limited"]["level"] == "silver" and not rows["limited"]["proved_for"], rows

    src.write_text("""
#include <pork/annotations.hpp>
#include <vector>
struct Item { int x; PORK_INVARIANT(x >= 0); };
struct Bag { std::vector<Item> items; };
int two(const Bag& b) { PORK_PRE(b.items.size() >= 2); return 8; }
int broken(const Bag& b) { return 42 / (b.items.size() == 2 ? 0 : 1); }
""")
    rows, _ = run([src], "--silver-small-witness", "--vector-bound=4")
    assert "witness" in log.read_text() and rows["two"]["level"] == "silver", rows
    assert "(error)" in rows["broken"]["verdict"], rows

    for body in ("n", "1"):
        src.write_text("""
#include <pork/annotations.hpp>
int callee(int n) { PORK_POST(int r, r > 0); return BODY; }
int caller(int x) { return 1 / callee(x); }
int unrelated(int x) { return x; }
""".replace("BODY", body))
        for flags in (["--no-silver-cache"], []):
            rows, trace = run([src], "--silver-function=caller", *flags)
            assert "not proved in this run" in rows["unrelated"]["verdict"]
            assert "caller stage=2" not in trace, trace
            if body == "n":
                assert "(error)" in rows["callee"]["verdict"], rows
                assert "relies on" in rows["caller"]["verdict"], rows
            else:
                assert rows["caller"]["level"] == rows["callee"]["level"] == "silver", rows

    units = root / "corpus" / "675_silver_induction_step_in_another_unit"
    name = "other_unit::invert_here"
    files = [units / "loops.cpp", units / "steps.cpp"]
    flags = ["--silver-function="+name, "--unwind=3", "--silver-first-timeout=8"]
    before = set((cache / "winners").glob("*.txt"))
    rows, _ = run(files, *flags)
    assert rows[name]["level"] == "silver", rows[name]
    winner, = set((cache / "winners").glob("*.txt")) - before
    winner.write_text("v1 cbmc:minisat growth=80\n")
    rows, trace = run(files, *flags)
    assert "stage=1 cbmc:minisat growth=80" in trace and "stage=2" not in trace, trace
    assert rows[name]["level"] == "silver" and "1 of 1 loop matched" in trace
