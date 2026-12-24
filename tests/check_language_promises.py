"""Check language promises without executing the analyzed fixtures."""
from pathlib import Path
import subprocess
import sys

data = Path(__file__).resolve().parent / "data/promises"


def analyze(*sources, jobs=1, options=(), flags=()):
    cmd = [sys.argv[1], "--color=never", "--no-warnings", f"--jobs={jobs}", *options,
           *(str(data / src) for src in sources), "--", "-std=c++23", *flags]
    return subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=60).stdout


def expect(output, name, verdict):
    assert f": {name}: {verdict}" in output, output


for jobs in (1, 4):
    for order in (("a.cpp", "b.cpp"), ("b.cpp", "a.cpp")):
        result = analyze(*order, jobs=jobs, options=("--trust", str(data / "abort.trust")))
        expect(result, "stop", "not-stone: [[noreturn]] function may return")
        for client in ("caller", "falls"):
            expect(result, client, "not-stone: calls non-stone 'stop'")
        for control in ("normal_local", "throwing_local", "throwing", "use_ordinary"):
            expect(result, control, "stone")

expect(analyze("layout.cpp"), "address", "stone")
packed = analyze("layout.cpp", flags=("-fpack-struct=1", "-Wno-address-of-packed-member"))
expect(packed, "address", "not-stone: packed field")
expect(packed, "direct", "stone")
