"""Compare default Stone with the experimental join proof on the same inputs."""
from pathlib import Path
import re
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


old = analyze(source, "--jobs=1")
new = analyze(source, "--thread-flow", "--jobs=1")
expected = set("send safe work immediate".split())
added = set("independent guarded split merge protectedCall protectedStart sum backEdge "
            "parenthesized doubleNegative guardLoop guardedPeer counted postTest joinOnce "
            "unconditionalFor parenthesizedSum singleIteration literalTrue".split())
rejected = set("missing early twice borrowed partialLoan detached moved escaping secondStart "
               "earlyBreak shortLoop earlySum repeatedJoin caughtLoan "
               "afterFailedJoin afterFailedVectorJoin beforeJoinThrow borrowedLater "
               "peerDoesNotJoinFirst competingPeer repeatedDo missingFor breakLive throwingStep "
               "breakBeforeJoin repeatForever parenthesizedTwice literalFalse repeatTrue".split())
assert old.keys() == new.keys() == expected | added | rejected, (old, new)
assert accepted(old) == expected, old
assert accepted(new) == expected | added, {n: new[n] for n in accepted(new) ^ (expected | added)}
for name in ("borrowed", "partialLoan", "earlySum", "caughtLoan", "afterFailedJoin", "afterFailedVectorJoin"):
    assert "may write" in new[name], (name, new[name])
assert "declared after" in new["borrowedLater"]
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
    assert reason in new[name], (name, new[name])
print("Accepted client variants", len(accepted(old)) - 3, "->", len(accepted(new)) - 3)
for prefix in ("720_", "918_"):
    path = next((root / "corpus").glob(prefix + "*.cpp"))
    before = analyze(path, "--jobs=1")
    after = analyze(path, "--jobs=1", "--thread-flow")
    assert before and before.keys() == after.keys()
    change = {"joinable_check"} if prefix == "918_" else set()
    assert accepted(after) == accepted(before) | change, (before, after)
assert accepted(analyze(source, "--thread-flow", "--jobs=4", "--loans=report")) == accepted(new)
