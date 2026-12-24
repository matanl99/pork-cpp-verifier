"""Keep direct Clang namespace queries in the origin module."""
from pathlib import Path
import re
import sys

adapter = Path(__file__).resolve().parents[1] / "adapters/clang"
origin = adapter / "LibraryOrigin.hpp"
failures = []
for source in sorted(adapter.rglob("*")):
    if source == origin or source.suffix not in {".cpp", ".hpp", ".h", ".cc", ".inc", ".in"}:
        continue
    text = source.read_text(encoding="utf-8")
    for match in re.finditer(r"\bisInStdNamespace\b", text):
        line = text.count("\n", 0, match.start()) + 1
        failures.append(f"{source.relative_to(adapter)}:{line}: use LibraryOrigin.hpp")
if failures:
    sys.exit("\n".join(failures))
