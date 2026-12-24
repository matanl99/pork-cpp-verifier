"""Probe the ESBMC nondeterministic input convention with distinct values."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

tool = shutil.which("esbmc")
if not tool:
    sys.exit(77)
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "probe.cpp"
    path.write_text("int probe(int a,int b,int c,int d,int e,int f,int g,int h){return a;}\n")
    raw = subprocess.check_output([sys.argv[1], path, "-std=c++23"], timeout=20)
    q = json.loads(raw)["reach"]
    marker, = q["markers"]
    values = [-2147483648, 2147483647, 0, 1, -1, 123456789, -987654321, 42]
    # One witness per tuple. Check both ends of the domain at each position,
    # including simultaneous distinct values to detect correlated arguments.
    for i in range(len(values)):
        condition = " || ".join(f"a{j} != {values[(j+i) % 8]}LL" for j in range(8))
        path.write_text(q["program"].replace("__ESBMC_assert(false,", f"__ESBMC_assert({condition},"))
        p = subprocess.run([tool, path, "--std", "c++23", "--function", "pork_cpp_probe",
                            "--bitwuzla", "--unwind", "1", "--overflow-check", "--multi-property"],
                           text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=15)
        witness = p.stdout.partition("Violated property:")[2].splitlines()
        assert p.returncode == 1 and len(witness) >= 3, p.stdout
        assert witness[2].strip() == marker["label"] and "VERIFICATION FAILED" in p.stdout, p.stdout
