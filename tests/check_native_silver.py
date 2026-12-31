"""Exercise the standalone entry point and the real ESBMC process boundary."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
esbmc = shutil.which("esbmc")
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src = root / "example.cpp"
    src.write_text("""
int half(int x) { return -(x / 2); }
int unsafe(int x) { return (x + 1) * 0; }
int bad_neg(int x) { return -x; }
int unsupported(int x) { return x ? x : 1; }
""")
    cache = root / "cache"
    cache.mkdir()
    report = root / "verdicts"
    log = root / "processes"
    tool = root / "esbmc"
    env = dict(os.environ, PATH=tmp, LOG=str(log), REAL=esbmc or "")

    def run(*extra, expected=0, flags=()):
        report.unlink(missing_ok=True)
        log.write_text("")
        p = subprocess.run([pork, "--silver", "--silver-prover=esbmc-cpp-native",
                            f"--silver-cache={cache}", f"--verdicts-out={report}",
                            *extra, src, "--", "-std=c++23", *flags], env=env, text=True,
                           capture_output=True, timeout=60)
        assert p.returncode == expected, (extra, p.returncode, p.stdout, p.stderr)
        # Only the standalone namespace is ever written.
        assert all(f.name == "standalone-cpp" for f in cache.iterdir()), list(cache.iterdir())
        if expected:
            assert not log.read_text() and not proofs()
            return
        run.stderr = p.stderr
        return {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}, p.stdout

    def proofs():
        return sorted((cache / "standalone-cpp" / "proofs").glob("*/*.proof"))

    def winners():
        return sorted((cache / "standalone-cpp" / "winners").glob("*.txt"))

    # The tool is asked for its version once per run. That is not a proof run.
    version = '[ "$1" = --version ] && { echo "ESBMC version 0.0.0 stand-in"; exit 0; }\n'

    run(expected=2)
    tool.write_text('#!/bin/sh\n' + version + 'echo "$@" >> "$LOG"\necho VERIFICATION SUCCESSFUL\n')
    tool.chmod(0o755)
    for option in ("--silver-auto", "--silver-cpp-prove", "--silver-strict",
                   "--silver-racers=minisat", "--silver-jobs=2", "--unwind=4", "--silver-solver=minisat"):
        run(option, expected=2)
    only = "--silver-function=half"
    rows, _ = run(only)
    assert rows["half"]["level"] != "silver" and len(log.read_text().splitlines()) == 1
    assert rows["half"]["limit"]["tool"] == "esbmc-cpp-native", rows
    assert not proofs() and not winners()
    tool.write_text('#!/bin/sh\n' + version + 'exec /bin/sleep 15\n')
    for flag, kind in (("--silver-timeout", "timeout"), ("--silver-budget", "budget")):
        rows, _ = run(only, flag + "=1")
        assert rows["half"]["limit"]["kind"] == kind, rows
        assert "raise " + flag in rows["half"]["verdict"], rows
    assert not proofs() and not winners()
    if not esbmc:
        sys.exit(77)
    real = '#!/bin/sh\n[ "$1" = --version ] && exec "$REAL" --version\necho "$@" >> "$LOG"\nexec "$REAL" "$@"\n'
    tool.write_text(real)
    rows, text = run()
    assert rows["half"]["level"] == "silver", rows
    assert "ESBMC C++ native" in text, text
    for name in ("unsafe", "bad_neg"):
        assert rows[name]["level"] != "silver" and rows[name]["limit"]["kind"] == "suspected finding", rows
    assert rows["unsupported"]["level"] != "silver"
    commands = log.read_text().splitlines()
    assert len(commands) == 4 and all("--std c++23" in c and "--bitwuzla" in c for c in commands), commands
    # Only the complete proof was saved, with a preference for its function.
    assert len(proofs()) == 1 and len(winners()) == 1, (proofs(), winners())
    assert "0 of 3 standalone proofs from cache" in run.stderr, run.stderr

    # Warm: the saved proof answers, the findings are asked again.
    rows, text = run(only)
    assert rows["half"]["level"] == "silver" and not log.read_text(), rows
    assert "ESBMC C++ native" in text and "1 of 1 standalone proofs from cache" in run.stderr, run.stderr
    rows, _ = run()
    assert rows["half"]["level"] == "silver" and rows["unsafe"]["level"] != "silver", rows
    assert len(log.read_text().splitlines()) == 2 and len(proofs()) == 1, log.read_text()

    # --no-silver-cache reads nothing and proves again.
    rows, _ = run(only, "--no-silver-cache")
    assert rows["half"]["level"] == "silver" and len(log.read_text().splitlines()) == 2, rows
    assert "saved 1 of 1 standalone proofs" in run.stderr, run.stderr

    # A cut-off file is no proof. The next run replaces it.
    saved = proofs()[0]
    whole = saved.read_bytes()
    saved.write_bytes(whole[:len(whole) // 2])
    rows, _ = run(only)
    assert rows["half"]["level"] == "silver" and len(log.read_text().splitlines()) == 2, rows
    assert saved.read_bytes() == whole
    rows, _ = run(only)
    assert rows["half"]["level"] == "silver" and not log.read_text(), rows

    # A tool that claims another version is another tool: asked again. Its
    # runs state a different version than it claimed, so nothing is saved.
    tool.write_text(real.replace('exec "$REAL" --version', '{ echo "ESBMC version 0.0.1 other"; exit 0; }'))
    for _ in range(2):
        rows, _ = run(only)
        assert rows["half"]["level"] == "silver" and len(log.read_text().splitlines()) == 2, rows
    assert len(proofs()) == 1, proofs()

    # A saved proof does not stand in for a tool that proves nothing, and a
    # preference alone proves nothing either.
    tool.write_text('#!/bin/sh\n' + version + 'echo "$@" >> "$LOG"\necho VERIFICATION SUCCESSFUL\n')
    rows, _ = run(only)
    assert rows["half"]["level"] != "silver" and len(log.read_text().splitlines()) == 1, rows
    saved.unlink()
    tool.write_text(real.replace('exec "$REAL" "$@"', 'echo VERIFICATION SUCCESSFUL'))
    rows, _ = run(only)
    assert rows["half"]["level"] != "silver" and winners() and not proofs(), rows
    tool.write_text(real)

    # The same file changes with the compile command. No expansion within
    # either function. A changed definition must go through the solver again.
    src.write_text("""
#if SAFE
int half(int x) { return x / 2; }
#else
int half(int x) { return x + 1; }
#endif
""")
    rows, _ = run(only, "--silver-jobs=1", flags=("-DSAFE=1",))
    assert rows["half"]["level"] == "silver" and len(log.read_text().splitlines()) == 2, rows
    rows, _ = run(only, "--silver-jobs=1", flags=("-DSAFE=1",))
    assert rows["half"]["level"] == "silver" and not log.read_text(), rows
    rows, _ = run(only, "--silver-jobs=1", flags=("-DSAFE=0",))
    assert rows["half"]["level"] != "silver" and len(log.read_text().splitlines()) == 1, rows
    src.write_text("int half(int x) { return x / DEN; }\n")
    rows, _ = run(only, flags=("-DDEN=2",))
    assert rows["half"]["level"] != "silver" and not log.read_text(), rows
