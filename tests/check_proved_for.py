"""Full proof first, checked fallback only on a resource limit."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
pork = Path(sys.argv[1]).resolve()
cbmc = shutil.which("cbmc")
if not cbmc:
    sys.exit(77)

source = r"""
#include <pork/annotations.hpp>
unsigned limited(unsigned x, unsigned y) {
  PORK_PROVED_FOR(x <= 4000 && y <= 4000 && x * y <= 160000);
  PORK_POST(unsigned r, r == x + y);
  return x + y;
}
unsigned inside() { return limited(4, 5); }
unsigned outside() { return limited(5000, 5); }
unsigned all(unsigned x, unsigned y) {
  PORK_PROVED_FOR(x < 100 && y > 0 && y <= x && x + y <= 100 && x - y <= 70 &&
                  x * y <= 500 && x / y < 5 && x % y == 0);
  return x;
}
int unsafe(int x) { PORK_PROVED_FOR(4 / x <= 10); return x; }
int overflow(int x) { PORK_PROVED_FOR(x + 1 <= 10); return x; }
int missing(int x) { PORK_PRE(x > 0); PORK_PROVED_FOR(x == 0); return x; }
int broken(int x) { PORK_PROVED_FOR(x > 0); return 5 / x; }
int ref(int x) { return x; }
PORK_EQUIVALENT(ref)
int partial(int x) { PORK_PROVED_FOR(x < 100); return x; }
PORK_EQUIVALENT(ref)
int wrong(int x) { PORK_PROVED_FOR(x < 100); return x == 101 ? 102 : x; }
PORK_EQUIVALENT(ref)
int complete(int x) { PORK_PROVED_FOR(x < 100); return x; }
"""

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "domain.cpp"
    src.write_text(source)
    lib = d / "lib.a"
    lib.write_bytes(b"!<arch>\n")
    receipt = d / "out.receipt"
    report = d / "out.jsonl"
    # Delay selected unrestricted queries only.
    # All actual answers, including the restricted checks, come from CBMC.
    shim = d / "cbmc"
    shim.write_text(r"""#!/bin/sh
if [ -f "$1" ] && ! grep -q '^#define PORK_APPLY_PROOF_BOUND\|^#define PORK_REACH_' "$1"; then
  if grep -Eq ' f_(limited|all)_.*__entry[(]' "$1" ||
     { grep -q 'pork_ra = f_partial_' "$1" && ! grep -q 'assume(f_partial_.*__scope(' "$1"; }; then
    echo "$1" >> "$PROOF_LOG"
    exec sleep 15
  fi
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], REAL_CBMC=cbmc, PROOF_LOG=str(d/"calls"))
    cmd = [pork, "--diamond", "--silver-eva=false", "--silver-hunt=0", "--silver-jobs=2",
           "--silver-timeout=2", "--silver-cache="+str(d/"cache"), "--verdicts-out="+str(report),
           "--receipt-out="+str(receipt), "--receipt-library="+str(lib), src, "--", "-std=c++23", "-I"+str(root/"include")]

    def run(environment):
        p = subprocess.run(cmd, env=environment, capture_output=True, text=True, timeout=90, check=True)
        print(p.stdout, p.stderr, flush=True)
        return {r["name"]: r for r in map(json.loads, report.read_text().splitlines())}, p.stdout + p.stderr

    for _ in range(2):
        rows, text = run(env)
        assert rows["limited"]["level"] == "gold"
        assert rows["limited"]["proved_for"] == "x <= 4000 && y <= 4000 && x * y <= 160000"
        assert rows["partial"]["level"] == "gold" and rows["partial"]["proved_for"] == "x < 100"
        assert not rows["partial"]["diamond"]["proved"]
        assert rows["complete"]["level"] == "diamond" and not rows["complete"]["proved_for"]
        assert rows["wrong"]["diamond"]["status"] == "different"
        for name in ("inside", "outside"):
            assert rows[name]["level"] == "silver" and not rows[name]["proved_for"], name
        for name in ("broken", "missing", "unsafe", "overflow"):
            assert "not silver (error)" in rows[name]["verdict"], name
        assert rows["all"]["level"] == "silver" and "x % y == 0" in rows["all"]["proved_for"]
        assert "3 of them only under PORK_PROVED_FOR" in text
        assert "PORK_PROVED_FOR is not needed" in text
        entry = receipt.read_text().split("  name limited\n")[1].split("\nfunction ")[0]
        assert "  level stone" in entry and "  assuming proved for x <= 4000" in entry and "\n  c " not in entry
        assert len((d/"calls").read_text().splitlines()) == 3

    # A larger budget can replace the cached timeout with complete evidence.
    cmd[cmd.index("--silver-timeout=2")] = "--silver-timeout=5"
    rows, _ = run(os.environ)
    assert rows["partial"]["level"] == "diamond" and not rows["limited"]["proved_for"]
    assert rows["all"]["level"] == "silver" and not rows["all"]["proved_for"]

    # Model A only sees up to 16 elements. B must start from the full
    # program and validate its own domain even if A found no witness.
    src.write_text(r"""
#include <span>
#include <pork/annotations.hpp>
int base(std::span<int> s,int x) { PORK_PRE(s.size() > 16); return 42 / x; }
int covered(std::span<int> s,int x) { PORK_PRE(s.size() > 16); PORK_PROVED_FOR(x != 0); return 42 / x; }
int ok(std::span<int> s,int x) { PORK_PRE(s.size() > 16); PORK_PROVED_FOR(x != 0); return x; }
int narrow(std::span<int> s,int x) { PORK_PROVED_FOR(x != 0); return s.size() > 16 ? 42 / x : 0; }
int invalid(std::span<int> s,int x) { PORK_PRE(s.size() > 16 || x != 0); PORK_PROVED_FOR(1 / x < 5); return x; }
int valid(std::span<int> s,int x) { PORK_PRE(s.size() > 16 || x == 0); PORK_PROVED_FOR(x == 1); return x; }
""")
    shim.write_text(r"""#!/bin/sh
if [ -f "$1" ] && grep -q ' f_narrow_.*__entry(' "$1" &&
   ! grep -Eq '^#define (PORK_APPLY_PROOF_BOUND|PORK_REACH_|PORK_VECTOR_B)' "$1"; then
    echo narrow >> "$PROOF_LOG"
    exec sleep 15
fi
exec "$REAL_CBMC" "$@"
""")
    cmd[cmd.index("--silver-timeout=5")] = "--silver-timeout=2"
    rows, text = run(env)
    assert "narrow" in (d/"calls").read_text()
    for name in ("base", "covered", "narrow"):
        assert "division by zero" in rows[name]["verdict"], name
    for name in ("ok", "valid"):
        assert rows[name]["level"] == "silver" and not rows[name]["size_bound"] and not rows[name]["proved_for"]
    assert "invalid PORK_PROVED_FOR expression" in rows["invalid"]["verdict"]
