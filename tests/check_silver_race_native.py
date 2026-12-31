"""The standalone ESBMC C++ participant in the Silver race.

Shims in front of the real cbmc and esbmc decide who answers first. Neither
shim invents an answer: it delays the real tool or runs it unchanged.
"""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent / "standalone_silver"))
from suite import path_without  # noqa: E402

real_cbmc = shutil.which("cbmc")
real_esbmc = shutil.which("esbmc")
if not real_cbmc or not real_esbmc:
    sys.exit(77)
pork = Path(sys.argv[1]).resolve()
NAME = "esbmc-cpp-native"
NOTE = "ESBMC C++ native"

SOURCE = """
int half(int x) { return x / 2; }
int bad(int x) { return 20 / x; }
int looped(int n) { int s = 0; for (int i = 0; i < 3; ++i) s += n % 7; return s; }
int caller(int x) { return half(x); }
"""

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "race.cpp"
    src.write_text(SOURCE)
    bin_dir = d / "bin"
    bin_dir.mkdir()
    cbmc = bin_dir / "cbmc"
    cbmc.write_text("""#!/bin/sh
if [ "$1" != --version ] && [ "$CBMC_DELAY" = all ]; then
    echo $$ >> "$PIDS"
    exec sleep 45
fi
exec "$REAL_CBMC" "$@"
""")
    esbmc = bin_dir / "esbmc"
    esbmc.write_text("""#!/bin/sh
case "$*" in
    *--version*) ;;
    *)
        echo run >> "$ESBMC_RUNS"
        if [ "$ESBMC_DELAY" = all ]; then
            echo $$ >> "$PIDS"
            exec sleep 45
        fi
        [ -n "$ESBMC_DELAY" ] && sleep "$ESBMC_DELAY"
        ;;
esac
exec "$REAL_ESBMC" "$@"
""")
    cbmc.chmod(0o755)
    esbmc.chmod(0o755)
    pids = d / "pids"
    runs = d / "esbmc-runs"
    with_both = str(bin_dir) + os.pathsep + os.environ["PATH"]

    def command(name, cache, report, racers, flags):
        return [pork, "--silver", "--silver-racers=" + racers, "--silver-function=" + name,
                "--silver-hunt=0", "--silver-eva=false", "--silver-fuzz-reach=false",
                "--silver-cache=" + str(cache), "--verdicts-out=" + str(report), *flags, src, "--", "-std=c++23"]

    def environment(cbmc_delay="", esbmc_delay="", path=with_both):
        return dict(os.environ, PATH=path, PIDS=str(pids), ESBMC_RUNS=str(runs), REAL_CBMC=real_cbmc,
                    REAL_ESBMC=real_esbmc, CBMC_DELAY=cbmc_delay, ESBMC_DELAY=esbmc_delay)

    def children_gone():
        for pid in pids.read_text().splitlines():
            assert not Path("/proc", pid).exists(), pid

    def run(name, *flags, racers="minisat," + NAME, cache="cache", cbmc_delay="", esbmc_delay="",
            path=with_both, invalid=False):
        pids.write_text("")
        runs.write_text("")
        report = d / "verdicts"
        report.unlink(missing_ok=True)
        p = subprocess.run(command(name, d / cache, report, racers, flags),
                           env=environment(cbmc_delay, esbmc_delay, path), text=True, capture_output=True, timeout=90)
        print(p.stderr, flush=True)
        if invalid:
            assert p.returncode == 2 and "racer" in p.stderr, p
            return
        assert p.returncode == 0, p
        children_gone()
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        return rows[name], p.stderr

    def files(cache):
        root = d / cache
        return sorted(str(p.relative_to(root)) for p in root.rglob("*") if p.is_file()) if root.exists() else []

    def standalone_files(cache):
        return [f for f in files(cache) if f.startswith("standalone-cpp/")]

    patient = "--silver-first-timeout=20"  # a busy machine must not turn a win into a retry
    # The standalone participant answers first: its proof is the verdict and
    # the waiting CBMC process group is stopped.
    r, log = run("half", patient, cbmc_delay="all")
    assert r["level"] == "silver" and NOTE in r["verdict"], r
    assert f"half stage=1 {NAME} budget=20s" in log and f"half winner={NAME}\n" in log, log
    assert "stage=2" not in log and "preferred=" not in log and pids.read_text() and runs.read_text(), log
    assert log.index("half stage=1 cbmc:minisat") < log.index(f"half stage=1 {NAME}"), log
    # The proof and the winner are saved in the standalone tree only: no
    # answer for the C model and no solver preference.
    proof, winner = standalone_files("cache")
    assert proof.startswith("standalone-cpp/proofs/") and winner.startswith("standalone-cpp/winners/"), files("cache")
    assert files("cache") == [proof, winner], files("cache")
    assert (d / "cache" / winner).read_text() == f"v1 {NAME}:bitwuzla\n"
    # A warm cache: the saved proof answers although both tools hang, and the
    # last winner starts first. No run of the tool is made for it.
    r, log = run("half", cbmc_delay="all", esbmc_delay="all")
    assert r["level"] == "silver" and NOTE in r["verdict"] and not runs.read_text(), r
    assert f"half preferred={NAME}\n" in log and f"half winner={NAME}\n" in log, log
    assert log.index(f"half stage=1 {NAME}") < log.index("half stage=1 cbmc:minisat"), log
    assert "1 of 1 standalone proofs from cache" in log, log
    # The C model cannot use that proof: CBMC alone has to prove it itself.
    r, log = run("half", "--silver-budget=1", racers="minisat", cbmc_delay="all")
    assert r["level"] != "silver" and r["no_answer"], r
    # Reading nothing, the tool is asked again and the proof is saved again.
    r, log = run("half", "--no-silver-cache", patient, cbmc_delay="all")
    assert r["level"] == "silver" and NOTE in r["verdict"] and runs.read_text() and "preferred=" not in log, r
    assert "saved 1 of 1 standalone proofs" in log and files("cache") == [proof, winner], log
    # Another body is another question.
    src.write_text(SOURCE.replace("x / 2", "x / 3"))
    r, log = run("half", patient, cbmc_delay="all")
    assert r["level"] == "silver" and runs.read_text() and "0 of 1 standalone proofs from cache" in log, log
    assert len(standalone_files("cache")) == 3, files("cache")
    src.write_text(SOURCE)

    # CBMC answers first: the ordinary verdict, and the standalone process
    # group is stopped. Both preferences name the CBMC solver.
    r, log = run("half", cache="cbmc", esbmc_delay="all")
    assert r["level"] == "silver" and NOTE not in r["verdict"], r
    assert "half winner=cbmc:minisat growth=8" in log and f"{NAME} no proof: cancelled" in log, log
    assert pids.read_text() and runs.read_text(), log
    entry, = [p for p in (d / "cbmc" / "winners").iterdir()]
    assert entry.read_text() == "v1 cbmc:minisat growth=8\n"
    winner, = standalone_files("cbmc")
    assert (d / "cbmc" / winner).read_text() == "v1 cbmc:minisat\n", files("cbmc")
    saved = files("cbmc")
    # A warm cache: the saved CBMC proof answers although both tools hang.
    # No standalone proof exists and none is assumed.
    r, log = run("half", cache="cbmc", cbmc_delay="all", esbmc_delay="all")
    assert r["level"] == "silver" and NOTE not in r["verdict"], r
    assert "preferred=cbmc:minisat growth=8" in log and "half winner=cbmc:minisat growth=8" in log, log
    assert f"preferred={NAME}" not in log and "cbmc:minisat growth=8 2 of 2 from cache" in log, log
    assert files("cbmc") == saved
    # A later standalone win changes the recorded winner, not the solver's
    # growth preference or the saved CBMC answers.
    r, log = run("half", "--no-silver-cache", patient, cache="cbmc", cbmc_delay="all")
    assert r["level"] == "silver" and NOTE in r["verdict"], r
    assert (d / "cbmc" / winner).read_text() == f"v1 {NAME}:bitwuzla\n"
    assert entry.read_text() == "v1 cbmc:minisat growth=8\n"
    assert [f for f in files("cbmc") if not f.startswith("standalone-cpp/")] == [f for f in saved if f != winner]

    # An unconfirmed violation never decides: CBMC's confirmed finding does.
    r, log = run("bad", cache="bad")
    assert "(error)" in r["verdict"] and "division by zero" in r["verdict"], r
    assert "bad winner=cbmc:minisat" in log and "stage=2" not in log, log
    # Without an answer from CBMC there is no verdict and no winner, and the
    # participant is not asked again in round two.
    r, log = run("bad", "--silver-first-timeout=6", "--silver-retry-timeout=2", cache="bad2", cbmc_delay="all")
    assert r["level"] != "silver" and r["no_answer"] and "winner=" not in log, r
    assert f"bad stage=1 {NAME} no proof: unconfirmed violation" in log, log
    assert "bad stage=2 cbmc:minisat" in log and f"bad stage=2 {NAME}" not in log, log
    assert not files("bad2")

    # Round two: stopped by the short first deadline, the participant gets
    # the longer one and wins there.
    r, log = run("half", "--silver-first-timeout=1", "--silver-retry-timeout=30", cache="two",
                 cbmc_delay="all", esbmc_delay="2")
    assert f"half stage=1 {NAME} no proof: " in log and f"half stage=2 {NAME} budget=30s" in log, log
    assert r["level"] == "silver" and NOTE in r["verdict"] and f"half winner={NAME}" in log, r

    # The function budget spans both rounds and both kinds of participant.
    r, log = run("half", "--silver-budget=1", cache="budget", cbmc_delay="all", esbmc_delay="all")
    assert r["level"] != "silver" and "budget exhausted" in r["verdict"] and "stage=2" not in log, r
    assert len(pids.read_text().splitlines()) == 2, pids.read_text()

    # A memory limit that stops the tool is no proof, and final.
    r, log = run("half", "--silver-memory=8", "--silver-first-timeout=2", "--silver-retry-timeout=2", cache="memory")
    assert r["level"] != "silver" and f"half stage=1 {NAME} no proof: " in log, r
    assert f"half stage=2 {NAME}" not in log and "winner=" not in log, log

    # Outside the domain the participant does not start.
    for name in ("looped", "caller"):
        r, log = run(name, cache="outside")
        assert r["level"] == "silver" and NOTE not in r["verdict"], r
        assert NAME not in log and not runs.read_text(), log

    # One job per participant, the standalone one included.
    run("half", "--silver-jobs=1", invalid=True)
    r, log = run("half", "--silver-jobs=2", cache="jobs")
    assert r["level"] == "silver", r
    run("half", "--silver-jobs=2", racers=f"minisat,minisat-raw,{NAME}", invalid=True)
    # It adds to CBMC solvers and cannot race alone or twice.
    run("half", racers=NAME, invalid=True)
    run("half", racers=f"minisat,{NAME},{NAME}", invalid=True)

    # Without the tool the configured CBMC solvers race as usual.
    without, mirror = path_without("esbmc")
    try:
        r, log = run("half", cache="missing", path=without)
        assert r["level"] == "silver" and NOTE not in r["verdict"], r
        assert f"esbmc not found, racing without {NAME}" in log and f"stage=1 {NAME}" not in log, log
        r, log = run("half", "--silver-jobs=1", cache="missing", path=without)
        assert r["level"] == "silver", r
    finally:
        shutil.rmtree(mirror)

    # Two runs at once on one cache, with opposite winners.
    pids.write_text("")
    runs.write_text("")
    started = []
    for i, delays in enumerate((("all", ""), ("", "all"))):
        report = d / f"verdicts{i}"
        started.append((report, subprocess.Popen(
            command("half", d / "shared", report, "minisat," + NAME, [patient]), env=environment(*delays),
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)))
    logs = []
    for report, p in started:
        _, err = p.communicate(timeout=90)
        assert p.returncode == 0, err
        row, = [r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r and r["name"] == "half"]
        assert row["level"] == "silver", row
        logs.append(err)
    assert f"half winner={NAME}" in logs[0] and "half winner=cbmc:minisat" in logs[1], logs
    children_gone()

    # Interrupting the run stops both process groups.
    pids.write_text("")
    p = subprocess.Popen(command("half", d / "stopped", d / "verdicts", "minisat," + NAME, []),
                         env=environment("all", "all"), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.monotonic() + 30
    while len(pids.read_text().splitlines()) < 2 and time.monotonic() < deadline:
        time.sleep(0.05)
    assert len(pids.read_text().splitlines()) == 2, pids.read_text()
    p.send_signal(signal.SIGTERM)
    p.wait(timeout=30)
    for _ in range(100):
        if not any(Path("/proc", pid).exists() for pid in pids.read_text().splitlines()):
            break
        time.sleep(0.05)
    children_gone()
    assert not files("stopped")
print("ok")
