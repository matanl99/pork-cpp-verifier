"""Whole-function races on the real CBMC path, including process cancellation."""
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

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "race.cpp"
    src.write_text("""
#include <vector>
int ok(int x) { return x; }
int bad(int x) { return 20 / x; }
int grows(std::vector<int> v) {
    for (int i = 0; i < 10; ++i) v.push_back(i);
    return v.back();
}
""")
    shim = d / "cbmc"
    shim.write_text("""#!/bin/sh
if [ "$1" != --version ]; then
    if [ "$DELAY" = reach ] && grep -q '^#define PORK_REACH_' "$1"; then
        echo $$ >> "$PIDS"
        exec sleep 45
    fi
    case "$DELAY:$*" in
        all:*|raw:*--no-sat-preprocessor*|wide:*--unwind\\ 97*)
            echo $$ >> "$PIDS"
            exec sleep 45
            ;;
    esac
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    pids = d / "pids"
    report = d / "verdicts"
    cache = d / "cache"

    def run(name, solvers="minisat,minisat-raw", *flags, delay="", invalid=False):
        pids.write_text("")
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-racers="+solvers, "--silver-function="+name,
                "--silver-hunt=0", "--silver-eva=false", "--silver-fuzz-reach=false",
                "--silver-cache="+str(cache), "--verdicts-out="+str(report),
                *flags, src, "--", "-std=c++23", "-I"+str(Path(__file__).resolve().parents[1] / "include")]
        env = dict(os.environ, PATH=tmp+os.pathsep+os.environ["PATH"], PIDS=str(pids),
                   REAL_CBMC=real, DELAY=delay)
        p = subprocess.run(args, env=env, text=True, capture_output=True, timeout=40)
        print(p.stderr, flush=True)
        if invalid:
            assert p.returncode == 2 and "--silver-racers" in p.stderr, p
            return p.stderr
        assert p.returncode == 0, p
        for pid in pids.read_text().splitlines():
            assert not Path("/proc", pid).exists(), pid
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        return rows[name], p.stderr

    original = src.read_text()
    # A whole file with two workers: two comparators Silver proves, a sort
    # whose comparator is no strict weak order (found by the order proof of
    # a three-element std::array, fast without the hunt) and a call Silver
    # does not translate. With --silver-function only the chosen one runs.
    orders = d / "orders.cpp"
    orders.write_text("""
#include <algorithm>
#include <array>
#include <random>
struct Point {
  int x = 0;
  int y = 0;
};
bool by_row(Point a, Point b) { return a.x < b.x || (a.x == b.x && a.y < b.y); }
bool clearly_less(int a, int b) { return a / 2 < b / 2 - 2; }
void sort_roughly(std::array<int, 3>& xs) { std::sort(xs.begin(), xs.end(), clearly_less); }
bool above_mean(std::mt19937& engine) {
  std::normal_distribution<double> sample;
  return sample(engine) > 0;
}
""")
    for selected in ([], ["--silver-function=sort_roughly"]):
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-racers=minisat,minisat-raw", "--silver-jobs=2",
                "--silver-hunt=0", "--silver-eva=false", "--silver-fuzz-reach=false",
                "--silver-cache="+str(d/("chosen" if selected else "full")),
                "--verdicts-out="+str(report), *selected, orders, "--", "-std=c++23"]
        result = subprocess.run(args, text=True, capture_output=True, timeout=40, check=True)
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        reason = rows["sort_roughly"]["verdict"]
        assert "(error)" in reason and "incomparability is transitive" in reason, reason
        assert "sort_roughly stage=2" not in result.stderr, result.stderr
        if not selected:
            assert "(not supported yet)" in rows["above_mean"]["verdict"], rows["above_mean"]
            assert rows["by_row"]["level"] == rows["clearly_less"]["level"] == "silver"
        # The race writes one proof event per function it decides.
        events = [r for r in map(json.loads, report.read_text().splitlines()) if "event" in r]
        decided = {e["name"]: e["result"] for e in events}
        assert len(decided) == len(events), events
        assert decided["sort_roughly"] == "error", events
        if not selected:
            assert decided["by_row"] == decided["clearly_less"] == "no error", events
        else:
            assert set(decided) == {"sort_roughly"}, events

    # The caller chosen alone, its callee with a finding: the race's event
    # is an error, as in the whole run (the dependency's finding counts).
    src.write_text("#include <pork/annotations.hpp>\n"
                   "int bad(int x) { PORK_POST(int r, r <= 20); return 20 / x; }\n"
                   "int caller(int x) { return bad(x); }\n")
    for chosen in ([], ["--silver-function=caller"]):
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-racers=minisat,minisat-raw", "--silver-jobs=2",
                "--silver-hunt=0", "--silver-eva=false", "--silver-fuzz-reach=false",
                "--silver-cache="+str(d/("dep-chosen" if chosen else "dep-full")),
                "--verdicts-out="+str(report), *chosen, src, "--", "-std=c++23",
                "-I"+str(Path(__file__).resolve().parents[1] / "include")]
        subprocess.run(args, text=True, capture_output=True, timeout=40, check=True)
        events = {r["name"]: r["result"] for r in map(json.loads, report.read_text().splitlines()) if "event" in r}
        assert events.get("caller") == "error", (chosen, events)

    src.write_text('#include <pork/annotations.hpp>\nint ref(int x) { return x; }\n'
                   'PORK_EQUIVALENT(ref)\nint wrong(int x) { return x == 0 ? 1 : x; }\n'
                   'int caller(int x) { return wrong(x); }\n')
    r, log = run("caller")
    assert "depends on an unproved PORK_EQUIVALENT" in r["verdict"], r
    assert "joint proof" in log and "stage=" not in log
    assert not (cache / "winners").exists()
    # A safety finding does not need the slow reachability query.
    src.write_text("int ok(int x) { if (x==4) return 7; return 10 / x; }\n")
    r, log = run("ok", "minisat", delay="reach")
    assert "(error)" in r["verdict"] and "stage=2" not in log and not pids.read_text(), r
    # A safety proof must wait for reachability.
    src.write_text("int ok(int x) { if (x==4) return 7; return x; }\n")
    r, log = run("ok", "minisat", "--silver-budget=1", delay="reach")
    assert pids.read_text() and r["level"] != "silver" and "stage=2" not in log, r
    src.write_text(original)
    run("ok", "minisat,minisat", invalid=True)
    run("ok", "unknown", invalid=True)
    run("ok", "minisat", "--silver-solver=minisat", invalid=True)
    run("ok", "minisat,minisat-raw", "--silver-jobs=1", invalid=True)
    # The message names the condition the command line breaks, and only that.
    for flag in ("--gold", "--diamond"):
        err = run("ok", "minisat,minisat-raw", flag, invalid=True)
        assert "not " + flag in err and "--silver-solver" not in err and "receipt" not in err, err
    err = run("ok", "minisat", "--silver-solver=minisat", "--keep-c=" + str(d / "c"), invalid=True)
    assert "--silver-solver" in err and "--keep-c" in err and "--gold" not in err, err
    err = run("ok", "minisat,minisat-raw", "--silver-jobs=1", invalid=True)
    assert "number of solvers (2)" in err, err
    r, log = run("bad", delay="raw")
    assert "(error)" in r["verdict"] and "stage=2" not in log and pids.read_text(), r
    r, log = run("ok", "minisat", "--silver-budget=1", delay="all")
    assert "budget exhausted" in r["verdict"] and "stage=2" not in log, r
    r, log = run("ok", delay="raw")
    assert r["level"] == "silver" and "stage=2" not in log, r
    r, log = run("grows", "minisat")
    assert "stage=2 cbmc:minisat growth=80" in log and r["level"] == "silver", r
    assert "up to 16" in r["verdict"], r
    winners = cache / "winners"
    entry, = [p for p in winners.iterdir() if p.read_text() == "v1 cbmc:minisat growth=80\n"]
    r, log = run("grows", "minisat-raw,minisat", delay="raw")
    assert "preferred=cbmc:minisat growth=80" in log and "stage=2" not in log
    assert "stage=1 cbmc:minisat growth=80" in log and "stage=1 cbmc:minisat-raw growth=8" in log
    assert r["level"] == "silver"
    old = entry.read_bytes()
    # Replay the unselected wide proof without starting a worker for it.
    def previous():
        return next(r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r and r["name"] == "grows")

    _, log = run("ok", "minisat", delay="all")
    assert "grows stage=" not in log and previous()["level"] == "silver" and not pids.read_text()
    src.write_text(original.replace("v.back()", "20 / int(v.size() - 10)"))
    _, log = run("ok", "minisat", delay="all")
    assert previous()["level"] != "silver" and not pids.read_text()
    assert entry.read_bytes() == old
    src.write_text("#include <vector>\nint grows(std::vector<int> v) { return 1 / int(v.size()); }\n")
    r, log = run("grows", "minisat")
    assert "(error)" in r["verdict"] and "stage=2" not in log and entry.read_bytes() == old
    _, log = run("grows", "minisat-raw")
    assert "preferred=" not in log and entry.read_bytes() == old
    _, log = run("grows", "minisat", "--no-silver-cache")
    assert "preferred=" not in log and "stage=1 cbmc:minisat growth=8" in log
    entry.write_text("v1 cbmc:minisat growth=999999\n")
    _, log = run("grows", "minisat")
    assert "preferred=" not in log and "stage=1 cbmc:minisat growth=8" in log
    # A preference can fail. The other model remains available once.
    entry.write_bytes(old)
    src.write_text("#include <vector>\nint grows(std::vector<int> v) { return int(v.size()); }\n")
    r, log = run("grows", "minisat", "--silver-first-timeout=1", delay="wide")
    assert "stage=1 cbmc:minisat growth=80" in log and "stage=2 cbmc:minisat growth=8" in log
    assert r["level"] == "silver" and entry.read_text() == "v1 cbmc:minisat growth=8\n"
