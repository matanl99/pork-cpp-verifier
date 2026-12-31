"""Default levels without a prover and --all on a mix of contracts."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / "include"


def run(folder, body, *flags, env=None):
    source = folder / "levels.cpp"
    source.write_text("#include <pork/annotations.hpp>\n" + body)
    report = folder / "levels.jsonl"
    report.unlink(missing_ok=True)
    result = subprocess.run(
        [pork, *flags, "--verdict=word", "--color=never", f"--verdicts-out={report}",
         source, "--", "-std=c++23", f"-I{include}"],
        text=True, capture_output=True, env=env)
    assert result.returncode in (0, 1), result
    rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
    return result.returncode, result.stdout, rows


mixed = """
int identity(int x) { return x; }
int checked(int x) { PORK_POST(int r, r == x); return x; }
PORK_EQUIVALENT(identity) int same(int x) { return x; }
PORK_EQUIVALENT(identity) int different(int x) { return x == 42 ? 43 : x; }
"""

with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    if sys.argv[2:] == ["--all"]:
        if not shutil.which("cbmc"):
            sys.exit(77)
        flags = ["--silver-jobs=1", "--no-silver-cache"]
        actual = run(folder, mixed, "--all", *flags)
        assert actual == run(folder, mixed, "--diamond", *flags), actual
        code, text, rows = actual
        # GLD-7: `same` is Diamond through PORK_EQUIVALENT without a
        # PORK_POST, so the at-most-one query is not asked for it.
        assert code == 0 and "3 silver, 2 gold (1 of them not shown at-most-one), 1 diamond" in text, text
        assert {k: v["level"] for k, v in rows.items()} == {
            "identity": "silver", "checked": "gold", "same": "diamond", "different": "stone"}, rows
        assert rows["different"]["diamond"]["status"] == "different", rows
        assert "input 0 = 42" in rows["different"]["diamond"]["detail"], rows
    else:
        env = dict(os.environ, PATH=tmp)
        help_text = subprocess.check_output([pork, "--help"], text=True, env=env)
        assert "--all" in help_text and "alias for --diamond" in help_text, help_text
        code, text, rows = run(folder, """
int plain(int x) { return x; }
int declared(int x) { PORK_DEPENDS_RESULT(x); return x; }
int broken(int x, int y) { PORK_DEPENDS_RESULT(x); return y; }
""", env=env)
        assert code == 1 and "broken: stone: not bronze" in text, text
        assert {k: v["level"] for k, v in rows.items()} == {
            "plain": "stone", "declared": "bronze", "broken": "stone"}, rows
        code, text, rows = run(folder, mixed, "--all", "--no-silver-cache", env=env)
        assert code == 0 and "cbmc not found" in text, text
        assert rows["same"]["level"] == "stone" and not rows["same"]["diamond"]["proved"], rows
        for levels in [("--all",), ("--diamond",), ("--gold",),
                       ("--all", "--diamond"), ("--diamond", "--all")]:
            flag = levels[-1]
            for other, expected in [("--silver-prover=esbmc", f"{flag} requires --silver-prover=cbmc"),
                                    ("--silver-racers=minisat", f"it runs plain Silver, not {flag}")]:
                error = subprocess.run([pork, *levels, other, folder / "levels.cpp", "--"],
                                       text=True, capture_output=True, env=env)
                assert error.returncode == 2 and expected in error.stderr, error
