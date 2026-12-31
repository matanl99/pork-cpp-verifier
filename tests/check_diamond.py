"""Compare the analyzer with ordinary compiled executions over every byte."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
include = f"-I{root / 'include'}"
binary = Path(sys.argv[1]).resolve()
if not shutil.which("cbmc"):
    sys.exit(77)


def check(folder, sources, *flags, mode="--diamond", jobs=1, style="word", env=None, log=None):
    report = folder / "report"
    paths = []
    for name, body in sources.items():
        path = folder / name
        path.write_text(body if name.endswith(".c") else "#include <pork/annotations.hpp>\n" + body)
        paths.append(path)
    standard = "-std=c11" if all(name.endswith(".c") for name in sources) else "-std=c++23"
    run = subprocess.run(
        [binary, mode, f"--silver-cache={folder / 'cache'}", "--silver-eva=false",
         f"--jobs={jobs}", f"--silver-jobs={jobs}", f"--verdict={style}", "--color=always" if style == "emoji" else "--color=never",
         f"--verdicts-out={report}", *flags, *paths, "--", standard, include], text=True, env=env,
        stdout=subprocess.PIPE, stderr=None if log is None else subprocess.PIPE, check=True)
    text = run.stdout
    if log is not None:
        log.append(run.stderr)
    return {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}, text


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    cases = [(0, 0, 0), (1, 0, 255), (0, 1, 255), (42, 42, 41), (0, 0, 128), (3, 5, 0)]
    src = ""
    for k, (lo, minimum, flip) in enumerate(cases):
        src += f"""
int spec{k}(unsigned char x) {{
  PORK_PRE(x >= {lo});
  return x == {flip} && {k} != 0 ? 256 : x;
}}
PORK_EQUIVALENT(spec{k}) int test{k}(unsigned char x) {{
  PORK_PRE(x >= {minimum});
  return x;
}}
"""
    rows, text = check(folder, {"byte.cpp": src})
    driver = '#include "byte.cpp"\n#include <cstdio>\nint main() {\n'
    for k, (lo, minimum, _) in enumerate(cases):
        driver += f"""
  bool ok{k} = true;
  for (int x = {lo}; x <= 255; ++x)
    if (x < {minimum} || spec{k}(x) != test{k}(x)) ok{k} = false;
  std::printf("%d\\n", ok{k});
"""
    (folder / "main.cpp").write_text(driver + "}\n")
    subprocess.run(["c++", "-std=c++23", include, "main.cpp", "-o", "native"], check=True, cwd=folder)
    outcomes = subprocess.check_output([folder / "native"], text=True).splitlines()
    for k, outcome in enumerate(outcomes):
        assert rows[f"test{k}"]["level"] == ("diamond" if outcome == "1" else "stone"), text
    print(len(outcomes), "exhaustive byte comparisons agree")

    state = root / "tests/data/diamond/state.cpp"
    rows, text = check(folder, {"state.cpp": state.read_text()})
    for name in ("reset", "Pair::third"):
        assert rows[name]["level"] == "diamond", text
    for name in ("skip", "both", "Pair::second"):
        assert rows[name]["diamond"]["status"] == "different", text
    assert "implementation this.a" in text and "reference this.b" in text, text
    assert "aliasing" in rows["move_to"]["diamond"]["detail"], text

    for name in ("Counter::replace", "Counter::inspect"):
        assert rows[name]["level"] == "diamond", text
    assert rows["Counter::overwrite"]["diamond"]["status"] == "different", text
    assert "implementation this.saved" in text and "reference this.saved" in text, text
    assert "unsupported replacement parameter" in rows["keep_too"]["diamond"]["detail"], text
    assert "unsupported receiver" in rows["Mixed::read"]["diamond"]["detail"], text

    assert rows["same_box"]["level"] == "diamond", text
    assert rows["other_box"]["diamond"]["status"] == "different", text
    assert "input 0.left.a" in text and "input 0.right.a" in text, text
    assert rows["narrow_box"]["diamond"]["domain"] == "uncovered", text
    assert "unsupported replacement parameter" in rows["copy_box"]["diamond"]["detail"], text

    assert rows["same_page"]["level"] == "diamond", text
    assert rows["other_page"]["diamond"]["status"] == "different", text
    assert "input 0.group.box.right.b" in text, text
    assert "unsupported replacement parameter" in rows["same_book"]["diamond"]["detail"], text

    pointer = root / "tests/data/diamond/pointer.c"
    rows, text = check(folder, {"pointer.c": pointer.read_text()})
    for name in ("set_same", "add_same"):
        assert rows[name]["level"] == "diamond", text
    for name in ("set_off", "overwrite"):
        assert rows[name]["diamond"]["status"] == "different", text
        diamond = rows[name]["diamond"]
        assert diamond["domain"] == "covered", diamond
        values = {}
        for label in ("input 0", "input 1", "implementation 0", "reference 0"):
            match = re.search(rf"^ +{label} = ([0-9]+)$", diamond["detail"], re.MULTILINE)
            assert match, diamond
            values[label] = int(match[1])
        if name == "set_off":
            assert (values["input 1"], values["implementation 0"], values["reference 0"]) == (7, 8, 7), diamond
        else:
            assert values["implementation 0"] == values["input 1"], diamond
            assert values["reference 0"] == values["input 0"], diamond
            assert values["implementation 0"] != values["reference 0"], diamond
    assert "unsupported replacement parameter" in rows["ignores"]["diamond"]["detail"], text
    assert "aliasing" in rows["two_swapped"]["diamond"]["detail"], text

    annotated = root / "tests/data/diamond/annotations.c"
    rows, text = check(folder, {"annotations.c": annotated.read_text()})
    assert rows["bits_masked"]["level"] == "diamond", text
    assert rows["bits_short_mask"]["diamond"]["status"] == "different", text
    assert "implementation = " in text and "reference = " in text, text

    buffer = root / "tests/data/diamond/buffer.cpp"
    rows, text = check(folder, {"buffer.cpp": buffer.read_text()})
    assert rows["head"]["level"] == "diamond", text
    blocked = rows["sum_span"]["diamond"]
    assert rows["sum_span"]["level"] == "stone", text
    assert blocked["status"] == "unknown" and blocked["domain"] == "unchecked" and not blocked["proved"], text
    reason = "not silver (model limit): pork model limit: PORK_EQUIVALENT: " + blocked["detail"]
    assert reason in rows["sum_span"]["verdict"] and reason in text, text
    limit = rows["sum_span"]["limit"]
    assert (limit["phase"], limit["tool"], limit["kind"], limit["rerun"]) == ("selection", "pork", "not run", ""), text
    assert blocked["detail"].startswith("reference sum_ptr is not Stone:"), text
    assert "ArraySubscriptExpr" in blocked["detail"], text
    for name in ("second", "ignores_empty_pointer"):
        assert rows[name]["diamond"]["status"] == "different", text
        assert "not silver (error)" in rows[name]["verdict"], text
    for name in ("shorter", "cannot_represent"):
        assert rows[name]["diamond"]["domain"] == "uncovered", text
    for name in ("wrong_type", "writable", "fixed_extent", "wrong_count"):
        assert "reference signature mismatch" in rows[name]["diamond"]["detail"], text
    for name in ("capped", "still_pointer"):
        assert rows[name]["level"] == "stone", text

    assert rows["changed"]["diamond"]["status"] == "different", text
    assert rows["excluded"]["diamond"]["domain"] == "uncovered", text
    for name, entries in [("changed", ["input span[1] = 123", "input span[2] = 456"]),
                          ("excluded", ["input span[2] = 777"])]:
        detail = rows[name]["diamond"]["detail"]
        for entry in entries:
            assert entry in detail and entry in text, text
        assert "input span[3]" not in detail, text
    assert "input span[" not in rows["ignores_empty_pointer"]["diamond"]["detail"], text
    assert "Diamond buffer exceeds model capacity" in rows["capped"]["diamond"]["detail"], text

    traversal = root / "tests/data/diamond/traversal.cpp"
    rows, text = check(folder, {"traversal.cpp": traversal.read_text()})
    for name in ("one_term", "one_index", "scan_empty", "init_once"):
        assert rows[name]["level"] == "diamond", text
    for name in ("scan", "scan_index"):
        result = rows[name]["diamond"]
        assert result["status"] == "different" and "input span[1]" in result["detail"], text
    assert rows["init_twice_would_match"]["diamond"]["status"] == "different", text
    assert rows["shortened"]["diamond"]["status"] == "different", text
    for name in ("rebound", "reread"):
        assert rows[name]["level"] == "diamond", text
    assert "assumption-free body" in rows["blocked_loop"]["diamond"]["detail"], text
    assert "Diamond buffer exceeds model capacity" in rows["scan_large"]["diamond"]["detail"], text

    if shutil.which("bitwuzla"):
        division = root / "tests/data/diamond/division.cpp"
        kept = folder / "division-c"
        rows, text = check(folder, {"division.cpp": division.read_text()}, "--silver-timeout=10",
                           "--keep-c", str(kept))
        marked = ("parts", "quotients", "array_sum", "span_sum", "mod_assign", "div_assign", "high")
        programs = [path.read_text() for path in kept.glob("*.c")]
        for name in (*marked, "positive", "negative"):
            assert rows[name]["level"] == "diamond", text
            # A fast SAT proof alone would hide a missing or spurious solver hint.
            equality = [src for src in programs if f"pork_ra = f_{name}_" in src]
            assert len(equality) == 1, name
            assert ("/* pork: diamond constant division */" in equality[0]) == (name in marked), name
        wrong = rows["wrong_divisor"]["diamond"]
        assert wrong["status"] == "different" and "input 1" in wrong["detail"], text

        # DIA-4: with --diamond-bitwuzla every equality query goes to
        # Bitwuzla first. Without the search pass the wrong rounds can only be
        # refuted by the equality query itself, and the summary shows that
        # Bitwuzla answered all four.
        rounds = (root / "tests/data/diamond/rounds.cpp").read_text()
        log = []
        (folder / "rounds").mkdir()
        rows, text = check(folder / "rounds", {"rounds.cpp": rounds}, "--silver-hunt=0", "--diamond-bitwuzla", log=log)
        for name in ("eight_paired", "hash_folded"):
            assert rows[name]["level"] == "diamond", text
        for name in ("eight_one_lost", "hash_one_off"):
            result = rows[name]["diamond"]
            assert result["status"] == "different", text
            assert "input 0" in result["detail"] and "implementation = " in result["detail"], text
            assert "reference = " in result["detail"], text
        assert "pork: diamond: Bitwuzla answered 4 of 4 equality queries" in log[0], log[0]

        # Without the option (the default), and with the option but without
        # Bitwuzla, the same pairs get today's comparison and wording: the
        # wrong ones are still refuted, the equal ones time out.
        hidden = folder / "no-bitwuzla"
        hidden.mkdir()
        solver_dir = Path(shutil.which("bitwuzla")).parent
        for tool in solver_dir.iterdir():
            if tool.name != "bitwuzla" and tool.is_file() and tool.stat().st_mode & 0o111:
                (hidden / tool.name).symlink_to(tool)
        path = [str(hidden)] + [d for d in os.environ["PATH"].split(":") if d and Path(d) != solver_dir]
        env = dict(os.environ, PATH=":".join(path))
        for where, flags, environment in (("rounds-default", (), None),
                                          ("rounds-sat", ("--diamond-bitwuzla",), env)):
            log = []
            (folder / where).mkdir()
            rows, text = check(folder / where, {"rounds.cpp": rounds}, "--silver-hunt=0", "--silver-timeout=2",
                               *flags, env=environment, log=log)
            for name in ("eight_one_lost", "hash_one_off"):
                assert rows[name]["diamond"]["status"] == "different", text
            for name in ("eight_paired", "hash_folded"):
                line = next(l for l in text.splitlines() if f" {name}: " in l)
                assert rows[name]["level"] == "stone" and "PORK_EQUIVALENT: timeout" in line, text
            assert "Bitwuzla answered" not in log[0], log[0]

        # DIA-8: a hash folded one element a round against four elements a
        # round, by step functions and with the rounds written inline. With --diamond-bitwuzla the rounds are
        # proved for every value, so the pair is Diamond for every length;
        # a wrong round is still refuted, with the input and both results.
        steps = (root / "tests/data/diamond/rounds_steps.cpp").read_text()
        (folder / "steps").mkdir()
        rows, text = check(folder / "steps", {"rounds_steps.cpp": steps}, "--silver-hunt=0", "--diamond-bitwuzla")
        for name in ("hash_fast", "hash_inline_fast"):
            fast = rows[name]
            assert fast["level"] == "diamond" and fast["size_bound"] == 0, text
            assert "by induction over rounds (4 against 1)" in fast["diamond"]["detail"], text
        wrong = rows["hash_fast_wrong"]["diamond"]
        assert wrong["status"] == "different" and "implementation = " in wrong["detail"], text
        # Without the option, and with it but without Bitwuzla, the rounds
        # time out under SAT and the pair keeps the bounded comparison and
        # its wording.
        for where, flags, environment in (("steps-default", (), None),
                                          ("steps-sat", ("--diamond-bitwuzla",), env)):
            (folder / where).mkdir()
            rows, text = check(folder / where, {"rounds_steps.cpp": steps}, "--silver-hunt=0",
                               "--silver-timeout=2", *flags, env=environment)
            for name in ("hash_fast", "hash_inline_fast"):
                line = next(l for l in text.splitlines() if f" {name}: " in l)
                assert rows[name]["level"] == "stone" and "PORK_EQUIVALENT: timeout" in line, text
            assert "induction over rounds" not in text, text
            assert rows["hash_fast_wrong"]["diamond"]["status"] == "different", text

    # The Gold probe remains bounded even when the rounds also prove
    # Silver. The second POST holds on reachable values but is not inductive.
    pairs = (root / "corpus/1363_gold_via.cpp").read_text()
    for mode, flags in (("--gold", ()), ("--diamond", ()), ("--gold", ("--silver-via-equivalent=false",))):
        rows, text = check(folder, {"pairs.cpp": pairs}, "--silver-hunt=0", "--silver-fuzz-reach=false",
                           *flags, mode=mode)
        for name in ("mask_pairs", "weak_pairs"):
            row = rows[name]
            assert row["level"] == "gold" and row["size_bound"] == 16, text
            assert row["verdict"].startswith("gold (up to 16 elements):") and "via" not in row["verdict"], text
            assert row["silver_via"] == ("mask" if name == "mask_pairs" and not flags else ""), text
        note = "  note: Silver for every length via PORK_EQUIVALENT(mask) (DIA-8)"
        assert text.count(note) == (0 if flags else 1), text
        if not flags:
            assert text.index(": mask_pairs:") < text.index(note) < text.index(": weak_pairs:"), text

    readonly = root / "tests/data/diamond/readonly.cpp"
    rows, text = check(folder, {"readonly.cpp": readonly.read_text()}, "--vector-bound=4")
    for name in ("array_loop", "fixed_loop", "ranged"):
        assert rows[name]["level"] == "diamond" and rows[name]["size_bound"] == 0, text
    for name in ("array_wrong", "fixed_wrong", "last"):
        assert rows[name]["diamond"]["status"] == "different", text
    for name in ("head", "limited_only_here"):
        assert rows[name]["level"] == "gold" and rows[name]["size_bound"] == 4, text
        assert rows[name]["diamond"]["status"] == "equal" and not rows[name]["diamond"]["proved"], text
    for name in ("array_wrong", "fixed_wrong", "last", "array_gap", "fixed_gap", "span_gap", "nonempty"):
        result = rows[name]["diamond"]
        detail = result["detail"]
        kind = "array" if name.startswith("array_") else "span"
        size = 4 if kind == "array" else int(re.search(r"input size = (\d+)", detail).group(1))
        elements = re.findall(rf"input {kind}\[(\d+)\] = ([^\n]+)", detail)
        assert [int(i) for i, value in elements] == list(range(size)), detail
        assert all(f"input {kind}[{i}] = {value}" in text for i, value in elements), text
        if name.endswith("_gap"):
            assert result["domain"] == "uncovered" and elements[1][1] == "42", detail
        if name == "nonempty":
            assert result["domain"] == "uncovered" and size == 0, detail
    assert "reference signature mismatch" in rows["wrong_extent"]["diamond"]["detail"], text
    for name in ("mutable_impl", "writable_impl"):
        assert "read-only integer buffer" in rows[name]["diamond"]["detail"], text

    fp = root / "tests/data/diamond/float.cpp"
    rows, text = check(folder, {"float.cpp": fp.read_text()})
    assert rows["copy"]["level"] == "diamond", text
    assert rows["neg"]["diamond"]["status"] == "different" and "-0 [1" in text, text
    assert rows["negate"]["diamond"]["status"] == "different", text
    assert rows["plus"]["diamond"]["status"] == "unknown", text

    demo = (root / "examples/diamond/replacement.cpp").read_text()
    for mode in ("--silver", "--gold", "--diamond"):
        rows, text = check(folder, {"demo.cpp": demo}, mode=mode)
        assert rows["equivalent"]["level"] == mode[2:], text
        assert rows["different"]["level"] == rows["narrower"]["level"] == "stone", text
        assert rows["narrower"]["diamond"]["domain"] == "uncovered", text
        assert "implementation = 43" in text and "reference = 42" in text, text
        assert "💎" not in text, text

    declaration = "namespace api { int spec(int); PORK_EQUIVALENT(spec) int impl(int); }"
    sources = {"decl.cpp": declaration, "impl.cpp": "namespace api { int impl(int a){return a;} }",
               "ref.cpp": "namespace api { int h(int x){return x;} int spec(int x){return h(x);} }"}
    before, text = check(folder, sources)
    assert before["api::impl"]["level"] == "diamond", text
    after, text = check(folder, sources, "--silver-function=api::impl", jobs=2, style="emoji")
    assert before["api::impl"] == after["api::impl"] and "💎" in text, text
    for change in ("return x ^ 1;", "return x;"):
        sources["ref.cpp"] = "namespace api { int h(int x){" + change + "} int spec(int x){return h(x);} }"
        rows, text = check(folder, sources, jobs=2)
        assert rows["api::impl"]["level"] == ("diamond" if change == "return x;" else "stone"), text
    sources["ref.cpp"] = "namespace api { int spec(int x){return x ^ 1;} }"
    rows, text = check(folder, sources)
    assert rows["api::impl"]["level"] == "stone", text
    sources["ref.cpp"] = "namespace api { int spec(int x){PORK_PRE(x==0); return x;} }"
    sources["impl.cpp"] = "namespace api { int impl(int x){PORK_PRE(x==0); return x;} }"
    rows, text = check(folder, sources)
    assert rows["api::impl"]["level"] == "diamond", text
    sources["ref.cpp"] = sources["ref.cpp"].replace("x==0", "x>=0")
    rows, text = check(folder, sources)
    assert rows["api::impl"]["diamond"]["domain"] == "uncovered", text

    cases = """
int r(int x) { return x; }
long r(long x) { return x; }
PORK_EQUIVALENT(static_cast<int (*)(int)>(r)) int overloaded(int x) {return x;}
int self(int);
PORK_EQUIVALENT(self) int self(int x){return x;}
int missing(int);
PORK_EQUIVALENT(missing) int no_body(int x){return x;}
PORK_EQUIVALENT(missing) long wrong(long x){return x;}
int shared(int x){return x;}
int spec(int x){return shared(x);}
PORK_EQUIVALENT(spec) int same(int x){return shared(x);}
PORK_EQUIVALENT(spec) int delegate(int x){return spec(x);}
int middle(int x){return spec(x);}
PORK_EQUIVALENT(spec) int indirect(int x){return middle(x);}
PORK_EQUIVALENT(spec) int bad_post(int x){PORK_POST(int y,y==0);return x;}
PORK_EQUIVALENT(spec) int broken(int x){return 1;}
int caller(int x){return broken(x);}
int empty(int x){PORK_PRE(x>0 && x<0);return x;}
PORK_EQUIVALENT(empty) int vacuous(int x){return x;}
int bad(int x){PORK_PRE(10/x==2);return x;}
PORK_EQUIVALENT(bad) int undefined_pre(int x){return x;}
PORK_EQUIVALENT(spec) int conflict(int);
PORK_EQUIVALENT(shared) int conflict(int x){return x;}
"""
    rows, text = check(folder, {"graph.cpp": cases})
    assert rows["overloaded"]["level"] == "diamond", text
    assert rows["same"]["diamond"]["shared"] == ["shared"], text
    for name in ("self", "no_body", "wrong", "delegate", "indirect", "bad_post", "broken",
                 "caller", "vacuous", "undefined_pre", "conflict"):
        assert rows[name]["level"] == "stone", text

    # Compare copies and sign changes independently, including two NaN payloads.
    (folder / "native_float.cpp").write_text("""
#include "float.cpp"
#include <bit>
#include <initializer_list>
#include <cstdint>
int main() {
  using U = std::uint32_t;
  for (U bits : {0u, 0x80000000u, 0x7f800000u, 0xff800000u, 0x7fc00001u,
                 0x7fc00002u, 0x3f800000u}) {
    float x = std::bit_cast<float>(bits);
    if (std::bit_cast<U>(copy(x)) != bits) return 1;
    if (std::bit_cast<U>(negate(x)) != (bits ^ 0x80000000u)) return 2;
  }
}
        """)
    subprocess.run(["c++", "-std=c++23", include, "native_float.cpp", "-o", "native_float"],
                   check=True, cwd=folder)
    subprocess.run([folder / "native_float"], check=True)

    # Include the reverse call direction, a cycle of proof obligations and
    # a postcondition that both bodies satisfy despite different results.
    more = """
int impl(int);
int calls_impl(int x){return impl(x);}
PORK_EQUIVALENT(calls_impl) int impl(int x){return x;}
int left(int);
PORK_EQUIVALENT(left) int right(int x){return x;}
PORK_EQUIVALENT(right) int left(int x){return x;}
int one(int x){PORK_POST(int r, r>0);return 1;}
PORK_EQUIVALENT(one) int two(int x){PORK_POST(int r, r>0);return 2;}
void nothing(){}
PORK_EQUIVALENT(nothing) void also_nothing(){}
int identity(int x){return x;}
PORK_EQUIVALENT(identity) int unbounded(int x){while(x>0) --x; return x;}
PORK_EQUIVALENT(identity) int stopped(int x){if(x==1) throw 1; return x;}
"""
    rows, text = check(folder, {"more.cpp": more})
    for name in ("left", "right", "impl", "two", "unbounded", "stopped"):
        assert rows[name]["level"] in ("stone", "not-stone"), text
    assert rows["two"]["diamond"]["status"] == "different", text
    assert rows["also_nothing"]["level"] == "silver", text

# On targets with 128-bit integers the proof must see the upper half, both
# when comparing results and when checking conversions and shift counts.
with tempfile.TemporaryDirectory() as tmp:
    rows, text = check(Path(tmp), {"wide.cpp": """
#ifdef __SIZEOF_INT128__
using U = unsigned __int128;
using I = __int128;
constexpr U top = U(1) << 127;
constexpr I low = -I(top - 1) - 1;
I minval() { PORK_POST(I r, r == low); return low; }
constexpr U float_max = ~U(0) << 104;
float fits(U x) { PORK_PRE(x == float_max); return static_cast<float>(x); }
float high(U x) { PORK_PRE(x == float_max + 1); return static_cast<float>(x); }
float any(U x) { return x; }
I from_double() { return static_cast<I>(-0x1p127); }
I from_float() { return static_cast<I>(-0x1p127f); }
I too_low() { return static_cast<I>(-0x1.0000000000001p127); }
I too_high() { return static_cast<I>(0x1p127); }
unsigned long long mul_high(unsigned long long a, unsigned long long b) {
  return static_cast<unsigned long long>((U(a) * b) >> 64);
}
bool wide_sum(long long a, long long b) { return I(a) + b > 0; }
U exact(U x) { PORK_POST(U r, r == (x ^ top)); return x ^ top; }
U multi() { PORK_POST(U r, r == 0 || r == top); return top; }
U wide_spec(U x) { return x ^ top; }
PORK_EQUIVALENT(wide_spec) U same(U x) { return x ^ top; }
PORK_EQUIVALENT(wide_spec) U different(U x) { return x; }
I overflow(I x) { return x + 1; }
unsigned long long narrow(U x) { PORK_PRE(x == top); return x; }
I shift(I x, U n) { PORK_PRE(n == top); return x << n; }
#else
int no_wide_type() { return 0; }
#endif
"""})
    if "no_wide_type" not in rows:
        assert "assuming target supports __int128" in text, text
        for name in ("mul_high", "wide_sum", "fits", "from_double", "from_float"):
            assert rows[name]["level"] == "silver", text
        for name in ("minval", "exact"):
            assert rows[name]["return_uniqueness"] == "at-most-one", text
        assert rows["multi"]["return_uniqueness"] == "multiple", text
        assert str(1 << 127) in rows["multi"]["return_witness"], text
        assert rows["same"]["level"] == "diamond", text
        assert rows["different"]["diamond"]["status"] == "different", text
        assert "arithmetic overflow on signed +" in text, text
        assert "floating-point conversion overflow" in text, text
        assert "float-to-integer conversion out of range" in text, text
        for name in ("overflow", "narrow", "shift", "high", "any", "too_low", "too_high"):
            assert rows[name]["level"] == "stone", text
        assert "integer conversion out of range" in text and "shift distance out of range" in text, text
