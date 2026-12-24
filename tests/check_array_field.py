"""Match field storage, its immutable length and the indexing contract."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
args = [sys.argv[1], "--color=never", "--jobs=1", "--no-warnings",
        "--trust", str(root / "examples/ownership/scalar.trust")]
if shutil.which("cbmc"):
    args += ["--silver", "--silver-jobs=1", "--no-silver-cache", "--silver-eva=false"]
args += [str(root / "examples/ownership/array_field.cpp"), "--", "-std=c++23",
         "-Wno-mismatched-new-delete", "-I" + str(root / "include")]
result = subprocess.run(args, text=True, capture_output=True, timeout=90, check=True)
rows = dict(re.findall(r":\d+:\d+: (.*?): ((?:stone|silver|not-stone).*)", result.stdout))
for func in ("mismatch", "changed"):
    if not rows.get(func, "").startswith("not-stone: local variable"):
        sys.exit(result.stdout + result.stderr)
if not rows.get("Samples::at", "").startswith("silver" if "--silver" in args else "stone"):
    sys.exit(result.stdout + result.stderr)
if not rows.get("Samples::unchecked", "").startswith("stone"):
    sys.exit(result.stdout + result.stderr)
if not rows.get("offset", "").startswith("not-stone: calls non-stone"):
    sys.exit(result.stdout + result.stderr)
if "--silver" in args and "owning array index" not in rows["Samples::unchecked"]:
    sys.exit(result.stdout + result.stderr)
