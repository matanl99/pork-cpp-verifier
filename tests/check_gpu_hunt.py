"""Opt-in OpenCL hardware checks. Run with a GPU build of pork and CBMC."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parent
pork = Path(sys.argv[1]).resolve()


def run(work, sample, gpu, cached=False, racers=None, why=False):
    mode = "hunt" if gpu else "off"
    cmd = [str(pork), "--silver", "--silver-eva=false", "--silver-prover=cbmc",
           "--silver-jobs=2", "--silver-gpu=" + mode, "--color=never",
           "--silver-cache=" + str(work / "cache")]
    if racers:
        # A race keeps no C files, so its cache is a directory of its own.
        cmd[-1] = "--silver-cache=" + str(work / ("race-" + sample + "-" + mode))
        cmd.extend(["--no-silver-cache", "--silver-racers=" + racers])
    elif not cached:
        cmd.extend(["--no-silver-cache", "--keep-c", str(work / sample / mode)])
    cmd.extend([str(root / "data/gpu" / (sample + ".cpp")), "--", "-std=c++23",
                "-I" + str(root.parent / "include")])
    start = time.monotonic()
    env = dict(os.environ)
    env.pop("PORK_GPU_WHY", None)
    if why:
        env["PORK_GPU_WHY"] = "1"
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=90, env=env)
    print(sample, mode, "race" if racers else "cached" if cached else "fresh", round(time.monotonic()-start, 3), "s")
    report = proc.stdout + proc.stderr
    if proc.returncode:
        raise RuntimeError(report)
    for line in report.splitlines():
        if "OpenCL hunt:" in line:
            print(line)
    if gpu and " without a check\n" not in report:
        raise RuntimeError("Expected the count of programs without a check\n" + report)
    return report


def expect(report, *phrases):
    for phrase in phrases:
        if phrase not in report:
            raise RuntimeError(f"Missing {phrase!r} in {report}")


with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    if "--skip-without-device" in sys.argv[2:]:
        # Under ctest: without an OpenCL device the test is skipped, not
        # failed. Any other outcome of the first run is checked below.
        probe = run(work / "probe", "integers", True)
        if re.search(r"OpenCL hunt: 0 confirmed by CBMC, 0 candidates, 0 misses, 0 unsupported, [1-9]", probe):
            print("No OpenCL device answered: skipped")
            sys.exit(77)
    findings = ["offset: stone: not silver (error): postcondition",
                "product: stone: not silver (error): arithmetic overflow",
                "denominator: stone: not silver (error): division by zero",
                "index_check: stone: not silver (error): array index out of bounds",
                "midpoint: stone: not silver (error): postcondition"]
    expect(run(work, "integers", False), *findings)
    expect(run(work, "integers", True), *findings, "5 confirmed by CBMC, 5 candidates")
    replays = [f for f in (work / "integers/hunt").glob("*.c")
               if "__CPROVER_assume((unsigned int)pork_a0 ==" in f.read_text()]
    if len(replays) != 5:
        raise RuntimeError(f"Expected five constrained CBMC replays, got {replays}")
    # In a race the search is a shared precheck: its findings end the race
    # before a solver starts, and the verdicts are those of the race alone.
    expect(run(work, "integers", False, racers="minisat,cadical"), *findings)
    expect(run(work, "integers", True, racers="minisat,cadical"), *findings,
           "5 confirmed by CBMC, 5 candidates")
    # --keep-c bypasses CachingProver. Populate an isolated cache with GPU
    # enabled and require all answers to be reused with GPU disabled.
    cache_work = work / "cache-test"
    cache_work.mkdir()
    populated = run(cache_work, "integers", True, cached=True)
    expect(populated, *findings, "5 confirmed by CBMC, 5 candidates")
    reused = run(cache_work, "integers", False, cached=True)
    expect(reused, *findings)
    cold = re.search(r"silver: 0 of ([1-9]\d*) from cache", populated)
    warm = re.search(r"silver: (\d+) of (\d+) from cache", reused)
    if not cold or not warm or warm.groups() != (cold[1], cold[1]):
        raise RuntimeError(f"Unexpected cache counts: {populated}\n{reused}")
    # 'rare' has a real error outside the sampled values. The proof must still run.
    expect(run(work, "controls", True),
           "1 confirmed by CBMC, 1 candidates, 2 misses, 1 unsupported, 0 unavailable",
           "safe: silver", "rare: stone: not silver (error): postcondition",
           "unsupported: stone: not silver (error)", "signed_input: stone: not silver (error)")
    # The reason for a program outside the search is written only when it is
    # asked for, and it names the function.
    if "pork-gpu-hunt:" in run(work / "quiet", "controls", True):
        raise RuntimeError("A reason was written without PORK_GPU_WHY")
    if sys.platform.startswith("linux"):
        report = run(work / "why", "controls", True, why=True)
        if not re.search(r"^pork-gpu-hunt: f_unsupported_\w+: unsupported: \S", report, re.M):
            raise RuntimeError(f"Expected the reason for the unsupported program: {report}")
    if sys.platform.startswith("linux"):
        expect(run(work, "reuse", True),
               "reciprocal: stone: not silver (error): division by zero",
               "same_expression: stone: not silver (error): division by zero",
               "safe_expression: silver",
               "2 confirmed by CBMC, 2 candidates, 1 misses",
               "1 kernel cache hits")
    # Branches, bounded loops, a struct with a vector, a string and a
    # string_view go through the instruction interpreter.
    if sys.platform.startswith("linux"):
        structured = ["branch: stone: not silver (error): division by zero",
                      "loops: stone: not silver (error): division by zero",
                      "Counters::read: stone: not silver (error): precondition",
                      "string_index: stone: not silver (error): precondition",
                      "view_index: stone: not silver (error): precondition",
                      "bounded: silver"]
        expect(run(work, "structured", False), *structured)
        expect(run(work, "structured", True), *structured,
               "5 confirmed by CBMC, 5 candidates, 1 misses, 0 unsupported, 0 unavailable")
        replays = [f for f in (work / "structured/hunt").glob("*.c")
                   if re.search(r" (self|pork_a\d+) = [{\-\d]", f.read_text())]
        if len(replays) != 5:
            raise RuntimeError(f"Expected five structured replays, got {replays}")
        # do loops, nested loops, a range-based for, an early return, a
        # shift in a loop and a switch in a loop.
        loops = [name + ": stone: not silver (error): division by zero" for name in
                 ("do_loop", "nested", "range_for", "early", "shifted", "switched")]
        loops.append("safe_loop: silver")
        expect(run(work, "loops", False), *loops)
        expect(run(work, "loops", True), *loops,
               "6 confirmed by CBMC, 6 candidates, 1 misses, 0 unsupported, 0 unavailable")
        # Structs by value and by reference, member functions, nested
        # members, std::vector and std::array.
        structs = [name + ": stone: not silver (error): " + what for name, what in
                   (("by_value", "division by zero"), ("by_ref", "division by zero"),
                    ("mutate", "division by zero"), ("returned", "division by zero"),
                    ("vec_index", "precondition"), ("vec_sum", "division by zero"),
                    ("vec_push", "division by zero"), ("vec_back", "precondition"),
                    ("Stack::top", "precondition"), ("stack_top", "precondition"),
                    ("arr_member", "precondition"))]
        structs += ["Point::sum: silver", "Point::shift: silver", "Box::width: silver",
                    "safe_struct: silver"]
        expect(run(work, "structs", False), *structs)
        expect(run(work, "structs", True), *structs,
               "12 confirmed by CBMC, 12 candidates, 4 misses, 0 unsupported, 0 unavailable")
        # std::string and std::string_view: element access, find, a digit
        # parser, a prefix, comparison with a constant, substr and append.
        strings = [name + ": stone: not silver (error): " + what for name, what in
                   (("last_char", "precondition"), ("find_x", "precondition"),
                    ("digits", "division by zero"), ("prefix", "precondition"),
                    ("compare", "division by zero"), ("substr_len", "precondition"),
                    ("append", "division by zero"), ("empty_front", "precondition"),
                    ("count_spaces", "division by zero"))]
        strings += ["first_char: silver", "safe_len: silver"]
        # The harness of a vector of string_view gives each element storage
        # from malloc. Its contents stay free in the replay.
        heap = [name + ": stone: not silver (error): " for name in
                ("total_length", "first_letters", "second_word")]
        heap.append("safe_words: silver")
        expect(run(work, "heap", False), *heap)
        expect(run(work, "heap", True), *heap, "0 unsupported, 0 unavailable")
        expect(run(work, "strings", False), *strings)
        report = run(work, "strings", True)
        expect(report, *strings, "0 unsupported, 0 unavailable")
        confirmed = re.search(r"OpenCL hunt: (\d+) confirmed by CBMC, (\d+) candidates", report)
        if not confirmed or int(confirmed[1]) < 9 or confirmed[1] != confirmed[2]:
            raise RuntimeError(f"Expected nine or more confirmed string findings: {report}")
        # Inputs chosen from the program's constants, the boundaries of
        # the type and small numbers, alone and combined.
        bounds = [name + ": stone: not silver (error): " + what for name, what in
                  (("countdown", "division by zero"), ("pair", "division by zero"),
                   ("triple", "arithmetic overflow"), ("low_short", "division by zero"),
                   ("high_byte", "division by zero"), ("next", "arithmetic overflow"),
                   ("below", "arithmetic overflow"), ("negate", "arithmetic overflow"),
                   ("wrap", "division by zero"), ("past", "division by zero"),
                   ("power", "division by zero"))]
        bounds.append("safe_bounds: silver")
        expect(run(work, "bounds", False), *bounds)
        expect(run(work, "bounds", True), *bounds,
               "11 confirmed by CBMC, 11 candidates, 1 misses, 0 unsupported, 0 unavailable")
        # Bit-fields: read, wrap on store, a signed field and two fields
        # with different values.
        bits = [name + ": stone: not silver (error): division by zero" for name in
                ("mode_div", "wraps", "both", "negative", "store")]
        bits.append("safe_bits: silver")
        expect(run(work, "bitfields", False), *bits)
        expect(run(work, "bitfields", True), *bits,
               "5 confirmed by CBMC, 5 candidates, 1 misses, 0 unsupported, 0 unavailable")
    # A temporary in a full expression, a string literal as a value, a
    # pointer parameter that the harness may make null, a long double
    # input, the jump into a catch handler, the stream that an output
    # statement writes, a vector and a span whose storage has the size
    # the input says, bytes read as the numbers of a struct and an array
    # of more elements than the search gives cells.
    if sys.platform.startswith("linux"):
        forms = [name + ": stone: not silver (error): " for name in
                 ("temporary", "literal", "through_pointer", "caught", "printed", "tired", "cleared", "framed", "big")]
        # SLV-2 rejects the x87 input before either search sees a proof program.
        forms.append("wide: stone: not silver (not supported yet): Silver does not handle "
                     "long double values in the target's x87 80-bit format")
        forms.append("safe_forms: silver")
        expect(run(work, "forms", False), *forms)
        expect(run(work, "forms", True), *forms,
               "OpenCL hunt: 10 confirmed by CBMC, 10 candidates,", ", 0 unsupported, 0 unavailable")
        # Every reason says what the program has, not where it was refused.
        report = run(work / "why-forms", "heap", True, why=True) + run(work / "why-controls", "controls", True, why=True)
        if "a limit or form checked at" in report:
            raise RuntimeError(f"A reason without a text: {report}")
    if "--fp64" in sys.argv[2:]:
        floating = ["square: stone: not silver (error)",
                    "quotient: stone: not silver (error)",
                    "doubled: stone: not silver (error)",
                    "half_value: silver",
                    "invalid: stone: not silver (error)"]
        expect(run(work, "floating", False), *floating)
        expect(run(work, "floating", True), *floating,
               "4 confirmed by CBMC, 4 candidates, 1 misses, 0 unsupported, 0 unavailable")
        # float with integers, loops, structs and conversions runs in the
        # instruction interpreter.
        # A function here has more than one error. Which one is first
        # depends on the search, so only the verdict is compared.
        mixed = [name + ": stone: not silver (error): " for name in
                 ("scale", "ratio", "to_int", "widen", "from_int", "big")]
        mixed.append("safe_float: silver")
        expect(run(work, "float_mixed", False), *mixed)
        expect(run(work, "float_mixed", True), *mixed,
               "6 confirmed by CBMC, 6 candidates, 1 misses, 0 unsupported, 0 unavailable")
        # The bits of a floating-point value read as an integer and back
        # (std::bit_cast, and memcpy in the contracts of std::signbit,
        # std::copysign and std::pow), and an infinity as a value: carried
        # along it is no finding, and a NaN that it makes is one. A function
        # that the program only declares (std::atan2, trusted and without a
        # contract) gives a sampled result.
        bits = [name + ": stone: not silver (error): " for name in
                ("double_bits", "float_bits", "from_bits", "sign", "magnitude", "inverse_square",
                 "cell", "least", "least_float", "cotangent")]
        bits += ["difference: stone: not silver (error): NaN on -", "carried: silver", "secant: silver",
                 "declared: stone: not silver (not supported): no contract for 'std::atan2'"]
        expect(run(work, "float_bits", False), *bits)
        expect(run(work, "float_bits", True), *bits,
               "12 confirmed by CBMC, 12 candidates, 2 misses, 0 unsupported, 0 unavailable")
        # std::variant as a tagged union, and functions whose bodies are in
        # the contract file.
        variant = [name + ": stone: not silver (error): " for name in
                   ("pass_gap", "run_speed", "which", "clamped", "distance")]
        variant.append("safe_variant: silver")
        expect(run(work, "variant", False), *variant)
        expect(run(work, "variant", True), *variant,
               "5 confirmed by CBMC, 5 candidates, 1 misses, 0 unsupported, 0 unavailable")
        replays = [f for f in (work / "variant/hunt").glob("*.c") if "{.a1=" in f.read_text()]
        if not replays:
            raise RuntimeError("Expected a replay that fills the second variant alternative")
        replays = [f for f in (work / "floating/hunt").glob("*.c")
                   if "__CPROVER_assume(pork_bits0.u ==" in f.read_text()]
        if len(replays) != 4:
            raise RuntimeError(f"Expected four floating-point replays, got {replays}")
