"""Compare the compact report with full verdicts, including qualified proofs."""
from collections import Counter
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
pork = Path(sys.argv[1]).resolve()


def run(source, *opts, status=0):
    p = subprocess.run([pork, *opts, f"--verdicts-out={report}", f"--reasons-out={reasons}",
                        str(root / source), "--", "-std=c++23", f"-I{root / 'include'}"],
                       cwd=tmp, capture_output=True, text=True, timeout=90)
    assert p.returncode == status, p
    return p


def compare(source, *opts, status=0):
    full = run(source, "--no-config", *opts, status=status)
    verdicts, why = report.read_bytes(), reasons.read_bytes()
    compact = run(source, "--no-config", "--ai-output", *opts, status=status)
    assert report.read_bytes() == verdicts and reasons.read_bytes() == why
    assert compact.stdout.splitlines()[-1].split("; assumptions:")[0] == full.stdout.splitlines()[-1]
    assert "from cache" not in compact.stderr and "induction:" not in compact.stderr
    assert "warning:" not in compact.stderr and "effort " not in compact.stderr
    if source == "corpus/01_basics.cpp":
        assert compact.stderr.count("not values") == 1 and "--silver" in compact.stderr, compact.stderr
    if status == 1:
        assert "error:" in compact.stderr and compact.stderr.count("error:") == full.stderr.count("error:")
    rows = [json.loads(line) for line in verdicts.splitlines()]
    counts = Counter(a["kind"] for row in rows for a in row["assuming"])
    for kind in ("trusted", "io", "bound", "unknown", "contract", "derived"):
        assert f"{kind}={counts[kind]}" in compact.stdout.splitlines()[-1].split()
    for row in rows:
        loc = row["loc"].rsplit(":", 1)[0] + ": " + row["name"]
        unmet = row["level"] not in ({"silver"} if "--silver" in opts else {"stone", "bronze"})
        conditional = row["assuming"] or row["size_bound"] or row["proved_for"] or "requires " in row["verdict"]
        assert (loc in compact.stdout) == bool(unmet or conditional), (row, compact.stdout)
    return compact.stdout


with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    report, reasons = tmp / "verdicts", tmp / "reasons"
    basics = "corpus/01_basics.cpp"
    out = compare(basics)
    assert "2 functions: not-stone: uses variable 'g'" in out and " [HLP-" in out, out
    compare("corpus/10_required.cpp", status=1)
    compare("corpus/09_trust.cpp", f"--trust={root / 'corpus/09_trust.trust'}")

    config = tmp / "pork.toml"
    config.write_text('[output]\nai_output = true\nhints = "no"\nsummary = "no"\n'
                      'progress = "yes"\ncolor = "always"\nassumptions = "full"\nsilver_findings = "all"\n')
    p = run(basics, f"--config={config}")
    assert " [HLP-" not in p.stdout and "; assumptions:" not in p.stdout and ": add:" not in p.stdout
    assert "\033[" in p.stdout and "\033[" in p.stderr, p
    p = run(basics, "--hints=yes", "--progress=no", "--ai-output", "--summary=yes",
            "--color=never", f"--config={config}")
    assert p.stdout == out and "\033[" not in p.stderr
    assert ": add:" in run(basics, "--ai-output=false", f"--config={config}", "--color=never").stdout
    groups = "tests/data/short_output/groups.cpp"
    assert "std::basic_string::" in run(groups, f"--config={config}").stdout
    assert "std::basic_string::" not in run(groups, "--ai-output", "--no-config").stdout

    if shutil.which("cbmc"):
        silver = ("--silver", "--silver-eva=false", "--silver-fuzz-reach=false", f"--silver-cache={tmp / 'cache'}")
        out = compare("corpus/29_silver_span.cpp", *silver, "--vector-bound=4")
        assert "silver (up to 4 elements)" in out and "not silver" in out, out
        # The Diamond detail includes the same reason followed by a trace.
        diamond = tmp / "diamond.cpp"
        diamond.write_text("#include <pork/annotations.hpp>\n"
                           "unsigned ref(unsigned x) { return x; }\n"
                           "PORK_EQUIVALENT(ref) unsigned other(unsigned x) { return x ^ 1U; }\n")
        flags = ("--no-config", "--diamond", *silver[1:])
        run(diamond, *flags)
        original = report.read_bytes()
        p = run(diamond, "--ai-output", *flags)
        assert p.stdout.count("different observable results") == 1, p.stdout
        assert report.read_bytes() == original
        rate = "tests/data/silver_findings/rate.cpp"
        assert "  finding:" not in run(rate, "--ai-output", "--no-config", *silver).stdout
        assert run(rate, f"--config={config}", *silver).stdout.count("  finding:") == 3
