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
  PORK_PRE(x < 1000000);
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
int slow(int ticks) {
  PORK_PRE(ticks >= 0 && ticks <= 600);
  PORK_PROVED_FOR(ticks <= 60);
  return ticks;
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
int recover(int x) { PORK_PRE(x >= 0); PORK_PROVED_FOR(x <= 4); return x; }
"""

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "domain.cpp"
    src.write_text(source)
    lib = d / "lib.a"
    subprocess.run([shutil.which("clang++") or "c++", "-std=c++23", "-I"+str(root/"include"), "-c", str(src),
                    "-o", str(d / "domain.o")], check=True, timeout=60)
    subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", str(lib), str(d / "domain.o")], check=True, timeout=60)
    receipt = d / "out.receipt"
    report = d / "out.jsonl"
    # Delay both safety attempts of slow and selected unrestricted queries.
    # All actual answers, including the restricted checks, come from CBMC.
    # A stalled prover spins rather than sleeps: the time limit counts CPU
    # time (SLV-240), so a spinning run stops after --silver-timeout, while
    # a sleeping one would run to four times the limit on the clock. The
    # timeout keeps the loop in pork's process group and ends it in any case.
    shim = d / "cbmc"
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && grep -q ' f_slow_.*__entry(' "$1" && ! grep -q '^#define PORK_REACH_' "$1"; then
  exec timeout --foreground 15 sh -c 'while :; do :; done'
fi
if [ -f "$1" ] && ! grep -q '^#define PORK_APPLY_PROOF_BOUND\|^#define PORK_REACH_' "$1"; then
  # Force an inconclusive ordinary self-test for a restricted and a full
  # proof. Only the matching domain harness can establish satisfiability.
  if grep -Eq ' f_(limited|recover)_.*__sat[(]' "$1"; then
    echo self >> "$PROOF_LOG"
    exec timeout --foreground 15 sh -c 'while :; do :; done'
  fi
  if grep -Eq ' f_(limited|all)_.*__entry[(]' "$1" ||
     { grep -q 'pork_ra = f_partial_' "$1" && ! grep -q 'assume(f_partial_.*__scope(' "$1"; }; then
    echo "$1" >> "$PROOF_LOG"
    exec timeout --foreground 15 sh -c 'while :; do :; done'
  fi
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], REAL_CBMC=cbmc, PROOF_LOG=str(d/"calls"))
    cmd = [pork, "--diamond", "--silver-auto=false", "--silver-eva=false", "--silver-hunt=0", "--silver-jobs=2",
           "--silver-timeout=2", "--silver-cache="+str(d/"cache"), "--verdicts-out="+str(report),
           "--receipt-out="+str(receipt), "--receipt-library="+str(lib), src, "--", "-std=c++23", "-I"+str(root/"include")]

    def run(environment):
        p = subprocess.run(cmd, env=environment, capture_output=True, text=True, timeout=90, check=True)
        print(p.stdout, p.stderr, flush=True)
        return {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}, p.stdout + p.stderr

    for _ in range(2):
        rows, text = run(env)
        slow = rows["slow"]
        assert slow["declared_proved_for"] == "ticks <= 60" and slow["no_answer"]
        assert not slow["proved_for"] and "within PORK_PROVED_FOR(ticks <= 60)" in slow["verdict"]
        assert "narrower bound" in slow["verdict"] and "(raise --silver-timeout)" not in slow["verdict"]
        assert rows["limited"]["declared_proved_for"] == rows["limited"]["proved_for"]
        assert rows["complete"]["declared_proved_for"] == "x < 100"
        assert not rows["inside"]["declared_proved_for"]
        assert "within PORK_PROVED_FOR" not in rows["broken"]["verdict"]
        summary = text.split("Outside the following ranges the proof gives no guarantee.")[1]
        assert summary.count(") proved for ") == 3 and "limited (" in summary and "partial (" in summary
        assert rows["limited"]["level"] == "gold"
        assert rows["limited"]["proved_for"] == "x <= 4000 && y <= 4000 && x * y <= 160000"
        assert rows["partial"]["level"] == "gold" and rows["partial"]["proved_for"] == "x < 100"
        assert not rows["partial"]["diamond"]["proved"]
        assert rows["complete"]["level"] == "diamond" and not rows["complete"]["proved_for"]
        assert rows["recover"]["level"] == "silver" and not rows["recover"]["proved_for"]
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
        calls = (d/"calls").read_text().splitlines()
        assert calls.count("self") == 2 and len(calls) == 5, calls

    # A larger budget can replace the cached timeout with complete evidence.
    cmd[cmd.index("--silver-timeout=2")] = "--silver-timeout=5"
    rows, _ = run(os.environ)
    assert rows["slow"]["level"] == "silver" and not rows["slow"]["proved_for"]
    assert rows["slow"]["declared_proved_for"] == "ticks <= 60"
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
    exec timeout --foreground 15 sh -c 'while :; do :; done'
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

    # Keep model A's success and explain the failed larger attempt.
    # Auto may return one timeout message for each solver it tried.
    src.write_text(r"""
#include <span>
#include <pork/annotations.hpp>
int dual(int x) { PORK_PROVED_FOR(x < 10); return x; }
int wide(std::span<int> s, int x) { PORK_PROVED_FOR(x < 10); return x; }
""")
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && ! grep -q '^#define PORK_REACH_' "$1" &&
   { grep -q ' f_dual_.*__entry(' "$1" ||
     { grep -q '^#define PORK_VECTOR_B' "$1" && grep -q ' f_wide_.*__entry(' "$1"; }; }; then
    exec timeout --foreground 15 sh -c 'while :; do :; done'
fi
exec "$REAL_CBMC" "$@"
""")
    cmd.insert(1, "--silver-solver=auto")
    rows, text = run(env)
    assert rows["dual"]["no_answer"] and "narrower bound" in rows["dual"]["verdict"]
    assert "(raise --silver-timeout)" not in rows["dual"]["verdict"]
    assert rows["wide"]["level"] == "silver" and rows["wide"]["size_bound"] == 16
    assert not rows["wide"]["proved_for"] and not rows["wide"]["no_answer"]
    note = next(line for line in text.splitlines() if "Proof for all sizes failed" in line)
    assert "within PORK_PROVED_FOR(x < 10)" in note and "(raise --silver-timeout)" not in note

    # Only the actual modeled size read is a permitted call. A size guard
    # does not restrict callers or suppress findings outside the range.
    src.write_text(r"""
#include <pork/annotations.hpp>
#include <vector>
#include <span>
#include <string>
#include <string_view>
#include <map>
struct Team { std::vector<int> players; };
struct Bag {
  std::vector<int> items;
  Team team;
  int count() const { PORK_PROVED_FOR(items.size() <= 4); return 42; }
  int nested() { PORK_PROVED_FOR(this->team.players.size() <= 4); return 42; }
  int outside() const {
    PORK_PROVED_FOR(items.size() <= 4);
    return 42 / (items.size() == 5 ? 0 : 1);
  }
  int impossible_size() const {
    PORK_PRE(items.size() > 4);
    PORK_PROVED_FOR(items.size() <= 4);
    return 42;
  }
};
static_assert(sizeof(std::map<int,int>::value_type) > 0);
int via_bag(const Bag& b) { return b.outside(); }
int vsize(const Team& t) { PORK_PROVED_FOR(t.players.size() <= 8); return 42; }
int view(std::string_view s) { PORK_PROVED_FOR(s.size() <= 4); return 0; }
int span_size(std::span<const int> s) { PORK_PROVED_FOR(s.size() <= 4); return 0; }
int text_size(const std::string& s) { PORK_PROVED_FOR(s.size() <= 4); return 0; }
int map_size(const std::map<int,int>& m) { PORK_PROVED_FOR(m.size() <= 4); return 0; }
int outside_size(std::string_view s) {
  PORK_PROVED_FOR(s.size() <= 4);
  return 42 / (s.size() == 5 ? 0 : 1);
}
int caller_size(std::string_view s) { return outside_size(s); }
int impossible(std::string_view s) { PORK_PRE(s.size() > 5); PORK_PROVED_FOR(s.size() <= 4); return 0; }
struct Fake {
  int size() const { return 1; }
  int count() const { return 1; }
};
int counted(const Fake& x) { PORK_PROVED_FOR(x.count() <= 4); return 1; }
int calls_counted(const Fake& x) { return counted(x); }
int bad_body(const Fake& x, int n) { PORK_PROVED_FOR(x.count() <= 4); return 42 / n; }
int fake_size(Fake x) { PORK_PROVED_FOR(x.size() == 1); return 0; }
int mutating(std::string_view s, int x) { PORK_PROVED_FOR(s.size() <= ++x); return 0; }
std::string_view global;
int hidden_size(int x) { PORK_PROVED_FOR(global.size() <= 4); return x; }
""")
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && grep -Eq ' f_(vsize|Bag__count|Bag__nested)_.*__entry[(]' "$1" &&
   ! grep -Eq '^#define (PORK_APPLY_PROOF_BOUND|PORK_REACH_)' "$1"; then
    exec timeout --foreground 15 sh -c 'while :; do :; done'
fi
exec "$REAL_CBMC" "$@"
""")
    cmd.remove("--silver-solver=auto")
    cmd.insert(1, "--vector-bound=6")
    rows, diagnostics = run(env)
    for method, field in (("count", "items"), ("nested", "team.players")):
        row = rows["Bag::" + method]
        assert row["level"] == "silver" and row["proved_for"].endswith(field + ".size() <= 4"), row
    assert "no witness" in rows["Bag::impossible_size"]["verdict"]
    assert rows["vsize"]["level"] == "silver"
    assert rows["vsize"]["proved_for"] == "t.players.size() <= 8"
    for name in ("view", "span_size", "text_size", "map_size"):
        assert rows[name]["level"] == "silver" and not rows[name]["proved_for"], name
        assert rows[name]["declared_proved_for"], name
    for name in ("outside_size", "caller_size", "Bag::outside", "via_bag"):
        assert "division by zero" in rows[name]["verdict"], name
    assert "no witness" in rows["impossible"]["verdict"]
    for name in ("fake_size", "counted", "calls_counted", "mutating", "hidden_size"):
        row = rows[name]
        assert row["level"] in ("silver", "gold", "diamond"), row
        assert not row["declared_proved_for"] and not row["proved_for"], row
    assert "division by zero" in rows["bad_body"]["verdict"]
    for problem in ("calls 'Fake::size'", "calls 'Fake::count'", "side effect in PORK_PROVED_FOR",
                    "unsupported size receiver"):
        assert "PORK_PROVED_FOR ignored: " + problem in diagnostics, diagnostics
