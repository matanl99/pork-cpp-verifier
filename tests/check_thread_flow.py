"""Check path-sensitive joins and the boundary of Silver translation."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
binary = Path(sys.argv[1]).resolve()
source = root / "tests/thread_flow/joins.cpp"


def analyze(path, *flags):
    with tempfile.TemporaryDirectory() as work:
        result = subprocess.run([binary, "--no-warnings", "--color=never", *flags,
                                 path, "--", "-std=c++23", "-I" + str(root / "include")],
                                text=True, capture_output=True, timeout=60, cwd=work)
    assert result.returncode == 0, result.stderr
    return dict(re.findall(r":\d+:\d+: ([\w:]+): (.*)", result.stdout))


def accepted(rows):
    return {name for name, verdict in rows.items() if verdict.startswith("stone")}


expected = set("send safe work immediate".split())
stone_only = set("independent guarded split merge protectedCall protectedStart sum backEdge "
            "parenthesized doubleNegative guardLoop guardedPeer counted postTest joinOnce "
            "unconditionalFor parenthesizedSum singleIteration literalTrue".split())
rejected = set("missing early twice borrowed partialLoan detached moved escaping secondStart "
               "earlyBreak shortLoop earlySum repeatedJoin caughtLoan "
               "afterFailedJoin afterFailedVectorJoin beforeJoinThrow borrowedLater "
               "peerDoesNotJoinFirst competingPeer repeatedDo missingFor breakLive throwingStep "
               "breakBeforeJoin repeatForever parenthesizedTwice literalFalse repeatTrue".split())
if "--silver" in sys.argv:
    if not shutil.which("cbmc"):
        sys.exit(77)
    rows = analyze(source, "--silver", "--silver-eva=false", "--silver-jobs=1",
                   "--no-silver-cache", "--silver-timeout=5", "--jobs=1")
    assert rows["immediate"].startswith("silver"), rows["immediate"]
    for name in stone_only:
        assert rows[name].startswith("stone: not silver (not supported yet)"), (name, rows[name])
    sys.exit(0)

rows = analyze(source, "--jobs=1")
assert rows.keys() == expected | stone_only | rejected, rows
assert accepted(rows) == expected | stone_only, {n: rows[n] for n in accepted(rows) ^ (expected | stone_only)}
for name in ("borrowed", "partialLoan", "earlySum", "caughtLoan", "afterFailedJoin", "afterFailedVectorJoin"):
    assert "may write" in rows[name], (name, rows[name])
assert "declared after" in rows["borrowedLater"]
for name, reason in [
    ("breakBeforeJoin", "without join()"),
    ("literalFalse", "without join()"),
    ("repeatForever", "join() twice"),
    ("repeatTrue", "join() twice"),
    ("missing", "without join()"),
    ("twice", "join() twice"),
    ("repeatedDo", "join() twice"),
    ("escaping", "unwind before join()"),
    ("throwingStep", "unsupported control flow"),
    ("competingPeer", "may write"),
]:
    assert reason in rows[name], (name, rows[name])
print("Accepted client variants", len(accepted(rows)) - 3)
for prefix, names in [
    ("720_", "total consume step spin readers one_writer writer_then_clear larger_after_clear "
             "lambda_readers vector_each_turn joined_in_loop"),
    ("918_", "send store joined joined_value joinable_check"),
]:
    path = next((root / "corpus").glob(prefix + "*.cpp"))
    corpus = analyze(path, "--jobs=1")
    assert accepted(corpus) == set(names.split()), corpus
assert accepted(analyze(source, "--jobs=4", "--loans=report")) == accepted(rows)
