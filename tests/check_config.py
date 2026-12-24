"""Layered TOML defaults. Run without external provers to make tool detection deterministic."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
example = Path(__file__).resolve().parents[1] / "examples/pork.toml"


def run(*options, expected=0):
    p = subprocess.run([pork, "--no-silver-cache", *options, "file.cpp", "--", "-std=c++23"],
                       cwd=root, env=env, capture_output=True, text=True, timeout=30)
    assert p.returncode == expected, (options, p)
    return p.stdout, p.stderr


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "file.cpp").write_text("int identity(int x) { return x; }\n")
    (root / "empty").mkdir()
    env = dict(os.environ, HOME=tmp, PATH=str(root / "empty"))
    env.pop("XDG_CONFIG_HOME", None)
    plain = run()
    assert "identity: stone" in plain[0] and "pork: silver:" not in plain[1], plain
    assert run(f"--config={example}") == plain

    user = root / ".config/pork/config.toml"
    user.parent.mkdir(parents=True)
    user.write_text('analysis.level = "gold"\nsilver.timeout = 12\n')
    out, err = run()
    assert "0 gold" in out and "0 diamond" not in out and "cbmc 12 s" in err, (out, err)

    env["XDG_CONFIG_HOME"] = str(root / "xdg")
    assert run() == plain
    user = root / "xdg/pork/config.toml"
    user.parent.mkdir(parents=True)
    user.write_text("""
[analysis]
level = "silver"
jobs = 1
[silver]
effort = "normal"
timeout = 17
budget = 50
""")
    out, err = run()
    assert "effort normal (cbmc 17 s)" in err and "function budget 50 s" in err, err
    project = root / "pork.toml"
    project.write_text("""
[analysis]
level = "all"
[silver]
budget = 0
eva = false
fuzz_reach = false
hunt = 0
""")
    out, err = run()
    assert "0 diamond" in out and "cbmc not found" in out, out
    assert "effort normal (cbmc 17 s)" in err, err
    assert not any(s in err for s in ("function budget", "frama-c not found", "cc not found", "hunt (")), err
    assert run("--no-config") == plain
    assert run("--silver=false") == plain
    assert run("--all=false") == plain
    assert run("--all", "--diamond=false") == plain
    assert run("--diamond", "--all=false") == plain
    assert "--all requires" in run("--silver-prover=esbmc", expected=2)[1]
    assert "--diamond requires" in run("--diamond", "--silver-prover=esbmc", expected=2)[1]
    (root / "options.rsp").write_text("--all --silver-racers=minisat")
    assert "plain Silver, not --all" in run("@options.rsp", expected=2)[1]
    (root / "options.rsp").write_text("--silver --silver-timeout=21 --silver-budget=61")
    out, err = run("@options.rsp")
    assert "0 gold" not in out and "0 diamond" not in out, out
    assert "effort normal (cbmc 21 s)" in err and "function budget 61 s" in err, err

    project.write_text('analysis.level = "bronze"\n')
    assert run() == plain  # A saved Silver budget does not force proof.
    for level in ("--gold", "--diamond", "--all"):
        out, err = run(level)
        assert "0 gold" in out and ("0 diamond" in out) == (level != "--gold"), out
        assert "function budget 50 s" in err, err

    for bad, why in [
        ("[analysis", "pork.toml:1:"),
        ("[unknown]", "unknown"),
        ("analysis.level = 'fast'", "analysis.level"),
        ("analysis.jobs = true", "analysis.jobs"),
        ("analysis.jobs = -1", "analysis.jobs"),
        ("analysis.jobs = 4294967296", "analysis.jobs"),
        ("silver.timeout = 1.0", "silver.timeout"),
        ("silver.eva = 1", "silver.eva"),
        ("silver.prover = 'other'", "silver.prover"),
        ("silver.unknown = 3", "silver.unknown"),
        ("silver.hunt = 1\nsilver.hunt = 2", "pork.toml:2:"),
    ]:
        project.write_text(bad)
        _, err = run(expected=2)
        assert "pork.toml" in err and why in err, (bad, err)

    # A broken local file must not prevent reproducible runs or access to help.
    assert run("--no-config") == plain
    assert run(f"--config={example}") == plain
    assert "--no-config" in run("--help")[0]
    assert "missing.toml" in run("--config=missing.toml", expected=2)[1]
    assert "cannot be combined" in run("--config=ci.toml", "--no-config", expected=2)[1]
