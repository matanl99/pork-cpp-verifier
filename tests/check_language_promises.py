"""Check language promises without executing the analyzed fixtures."""
from pathlib import Path
import shutil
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

if shutil.which("cbmc"):
    proof = ("--silver", "--silver-eva=false", "--silver-jobs=1", "--no-silver-cache")
    for flag in ("", "-ffinite-math-only", "-ffast-math", "-fno-signed-zeros"):
        output = analyze("finite.cpp", options=proof, flags=(flag,) if flag else ())
        expect(output, "only_integer", "silver")
        for name in ("from_bits", "calls_float"):
            expect(output, name, "stone: not silver (model limit)" if flag else "silver")
        if flag:
            assert flag in output, output

    for flag in ("", "-m32", "--target=x86_64-pc-windows-msvc", "-fshort-wchar"):
        output = analyze("model.cpp", options=proof, flags=(flag,) if flag else ())
        for name in ("twice", "next"):
            expect(output, name, "stone: not silver (model limit): target ABI" if flag else "silver")

redirect = analyze("definitions.cpp", "redirect.cpp", jobs=2)
for name in ("helper", "helper2"):
    expect(redirect, name, "not-stone: function has an asm label")
for name in ("use_asm", "use_pragma"):
    expect(redirect, name, "not-stone: calls function with an asm label")

if shutil.which("cbmc"):
    for flags in ((), ("-mfma",), ("-march=haswell",), ("-mfma", "-ffp-contract=off")):
        result = analyze("fma.cpp", options=proof, flags=flags)
        if flags and "-ffp-contract=off" not in flags:
            expect(result, "fused", "stone: not silver (model limit)")
            assert "contraction" in result, result
        else:
            expect(result, "fused", "silver")
        for name in ("local_contract", "nested_reassociate", "local_stdc"):
            expect(result, name, "stone: not silver (model limit)")
        expect(result, "integer_control", "silver")

for jobs in (1, 4):
    result = analyze("analysis_type.cpp", "model.cpp", jobs=jobs)
    expect(result, "value_size", "not-stone: PORK_ANALYSIS changes project code at")
    assert "analysis_type.hpp:3 (STN-128)" in result, result
    expect(result, "twice", "stone")
