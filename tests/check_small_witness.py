"""One-element witnesses must leave full safety and proof ranges intact."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

source = """
#include <vector>
#include <pork/annotations.hpp>
struct Item { int x; PORK_INVARIANT(x >= 0); };
struct Bag { std::vector<Item> items; };
int one(const Bag& b) {
  PORK_PRE(b.items.size() >= 1);
  return 7;
}
int two(const Bag& b) {
  PORK_PRE(b.items.size() >= 2);
  return 8;
}
int branch(const Bag& b) {
  if (b.items.size() >= 2)
    return 7;
  return 1;
}
int broken(const Bag& b) {
  return 42 / (b.items.size() == 2 ? 0 : 1);
}
int invalid(const Bag& b) {
  PORK_PROVED_FOR(1 / (b.items.size() == 2 ? 0 : 1) <= 10);
  return 9;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "input.cpp"
    src.write_text(source)
    report = d / "report"
    include = Path(__file__).resolve().parents[1] / "include"

    def run(name, *flags):
        keep = d / name
        args = [sys.argv[1], "--silver", "--silver-eva=false", "--silver-hunt=0",
                "--silver-fuzz-reach=false", "--silver-timeout=5", "--silver-jobs=2",
                "--vector-bound=4", "--silver-cache="+str(d/"cache"), "--verdicts-out="+str(report),
                "--keep-c", str(keep), *flags, str(src), "--", "-std=c++23", "-I"+str(include)]
        report.unlink(missing_ok=True)
        p = subprocess.run(args, capture_output=True, text=True)
        assert report.exists(), p.stdout + p.stderr
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        return rows, [f.read_text() for f in keep.glob("*.c")]

    plain, normal = run("plain")
    small, queries = run("small", "--silver-small-witness")
    marker = "#define PORK_SINGLE_INPUT 1"
    assert not any("PORK_SINGLE_INPUT" in q for q in normal)
    assert "invalid PORK_PROVED_FOR expression" in small["invalid"]["verdict"]
    for name in ("one", "two", "branch", "invalid", "broken"):
        level = "stone" if name in ("invalid", "broken") else "silver"
        assert plain[name]["level"] == small[name]["level"] == level, small[name]
        assert not small[name]["no_answer"]

    def attempts(name, reach):
        return {marker in q for q in queries
                if "f_"+name+"_" in q.rstrip().splitlines()[-2]
                and ("#define PORK_REACH_" in q if reach else "__sat(" in q.rstrip().splitlines()[-2])}

    for q in queries:
        if marker in q:
            assert ".size == 1ul" in q and "#define PORK_APPLY_PROOF_BOUND" not in q
            assert "#define PORK_REACH_" in q or "__sat(" in q.rstrip().splitlines()[-2]
    for reach in (False, True):
        assert attempts("one", reach) == {True}
        assert attempts("two", reach) == {True, False}
    assert attempts("branch", True) == {True, False}
