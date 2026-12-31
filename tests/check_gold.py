"""End-to-end Pork Gold checks against CBMC, including Silver compatibility."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]


def run(mode, source, *options, cache=None):
    with tempfile.TemporaryDirectory() as tmp:
        report = Path(tmp) / "results.jsonl"
        result = subprocess.run(
            [sys.argv[1], mode, f"--silver-cache={cache}" if cache else "--no-silver-cache",
             "--silver-jobs=1", "--silver-eva=false", "--color=never", "--verdict=word",
             f"--verdicts-out={report}", *options, str(source),
             "--", "-std=c++23", f"-I{root / 'include'}"],
            stdout=subprocess.PIPE, text=True, check=True)
        rows = [r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r]
        return result.stdout, {row["name"]: row for row in rows}


if shutil.which("cbmc") is None:
    print("SKIP cbmc is missing")
    sys.exit(77)

demo = root / "examples/gold/contracts.cpp"
for mode in ("--silver", "--gold"):
    text, rows = run(mode, demo, "--silver-counterexample")
    for name in ("maximum", "withdraw", "nonnegative"):
        assert rows[name]["level"] == mode[2:] and f"{name}: {mode[2:]}" in text, text
    assert rows["unchecked_maximum"]["level"] == "silver", text
    assert rows["broken_maximum"]["level"] == "stone", text
    assert "postcondition" in text and "counterexample" in text, text
    if mode == "--gold":
        assert "4 silver, 3 gold" in text, text
        assert rows["unchecked_maximum"]["gold"] == "no-post", rows
        assert rows["broken_maximum"]["gold"] == "not-silver", rows
    else:
        assert all("gold" not in row for row in rows.values()), rows

with tempfile.TemporaryDirectory() as tmp:
    cache = Path(tmp) / "cache"
    _, all_rows = run("--gold", demo, cache=cache)
    _, selected = run("--gold", demo, "--silver-function=maximum", cache=cache)
    assert selected == all_rows, (selected, all_rows)
    source = Path(tmp) / "contracts.cpp"
    source.write_text('''#include <pork/annotations.hpp>
#include <vector>
int two_posts(int x) {
  PORK_POST(int r, r == x);
  PORK_POST(int r, r != 0);
  return x;
}
int unsafe(int x) {
  PORK_POST(int r, r >= 0);
  return x < 0 ? -x : x;
}
int impossible(int x) {
  PORK_PRE(x > 0 && x < 0);
  PORK_POST(int r, r == 1);
  return 0;
}
int depends_on_failure(int x) {
  PORK_POST(int r, r != 0);
  return two_posts(x);
}
int trivial(int x) { PORK_POST(int r, true); return x; }
int same(int x) { PORK_POST(int r, r == r); return x; }
float finite(float x) { PORK_POST(float r, r == r); return x; }
int pre_only(int x) { PORK_PRE(x >= 0); PORK_POST(int r, x >= 0); return x; }
int weak(int x) { PORK_POST(int r, x != 7 || r == 0); return 0; }
int combined(int x) { PORK_POST(int r, true); PORK_POST(int r, r == x); return x; }
int defined(int x) { PORK_POST(int r, r / r == 1); return 1; }
void kept(int& x) { PORK_UNCHANGED(x); }
void redundant(int& x) { PORK_UNCHANGED(x); PORK_POST(void, x == PORK_OLD(x)); }
struct Counter {
  int value;
  void reset() { PORK_POST(void, value == 0); value = 0; }
};
unsigned long shrunk(std::vector<int>& v) {
  PORK_PRE(v.size() >= 2);
  PORK_POST(unsigned long r, r == 1);
  v.resize(1);
  return v.size();
}
''')
    text, rows = run("--gold", source, "--vector-bound=4")
    for name in ("two_posts", "unsafe", "impossible", "depends_on_failure"):
        assert rows[name]["gold"] == "not-silver", text
    for name in ("trivial", "same", "finite", "pre_only", "redundant", "defined"):
        assert rows[name]["level"] == "silver" and rows[name]["gold"] == "nonrestricting", text
    for name in ("weak", "combined", "Counter::reset", "shrunk"):
        assert rows[name]["gold"] == "proved" and rows[name]["level"] == "gold", text
    assert rows["kept"]["gold"] == "no-post", text
    assert rows["shrunk"]["size_bound"] == 4 and "gold (up to 4 elements)" in text, text
    assert "unproven postcondition" in text, text

    # An alternative admitted only beyond the reported bound cannot earn Gold.
    # A helper seen through a modular contract cannot stand in for its body.
    source.write_text('''#include <pork/annotations.hpp>
#include <string>
int only_above(const std::string& s) {
  PORK_POST(int r, s.size() <= 4 || r == 1);
  return 1;
}
bool ok(int x) { PORK_POST(bool r, r == (x >= 0)); return x >= 0; }
int calls_post(int x) { PORK_POST(int r, ok(r)); return 0; }
void change(int* x) { PORK_PRE(x != nullptr); PORK_POST(void, *x == 7); *x = 7; }
void change_both(int& a, int& b) { PORK_POST(void, a == b); a = 1; b = 1; }
''')
    for n, result in ((4, "nonrestricting"), (8, "proved")):
        text, rows = run("--gold", source, f"--vector-bound={n}", cache=cache)
        assert rows["only_above"]["size_bound"] == n and rows["only_above"]["gold"] == result, text
        assert rows["calls_post"]["level"] == "silver" and rows["calls_post"]["gold"] == "unknown", text
        for name in ("change", "change_both"):
            assert rows[name]["level"] == "gold", text

# Uniqueness has the opposite polarity from the ordinary Gold witness.
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "unique.cpp"
    source.write_text("""#include <pork/annotations.hpp>
#include <cmath>
int exact(int x) {
  PORK_PRE(x == 7);
  PORK_POST(int r, x != 7 || r == 1);
  return 1;
}
int bit(int position) {
  PORK_PRE(position == 5);
  PORK_POST(int r, r == 0 || r == 1);
  return 0;
}
double zero(bool sign) {
  PORK_POST(double r, r == 0.0);
  return sign ? -0.0 : 0.0;
}
double signed_zero(bool sign) {
  PORK_POST(double r, r == 0.0 && std::signbit(r) == sign);
  return sign ? -0.0 : 0.0;
}
float copied_zero(bool sign) {
  PORK_POST(float r, r == 0.0f && std::signbit(r) == sign);
  return std::copysign(0.0f, sign ? -1.0f : 1.0f);
}
int changed(int& x) {
  PORK_POST(int r, r == x);
  x = 1;
  return x;
}
int unconstrained() {
  PORK_POST(int r, true);
  return 0;
}
""")
    text, rows = run("--gold", source)
    assert rows["exact"]["return_uniqueness"] == "at-most-one", text
    for name in ("signed_zero", "copied_zero"):
        assert rows[name]["level"] == "gold" and rows[name]["return_uniqueness"] == "at-most-one", text
    assert rows["changed"]["return_uniqueness"] == "unsupported", text
    assert "POST return values per input: unsupported" not in text, text
    assert rows["unconstrained"]["return_uniqueness"] == "multiple", text
    assert rows["unconstrained"]["gold"] == "nonrestricting", text
    for name in ("bit", "zero"):
        assert rows[name]["return_uniqueness"] == "multiple" and rows[name]["level"] == "gold", text
    witness = rows["bit"]["return_witness"]
    assert "position = 5" in witness, text
    assert {line.split(" = ")[1] for line in witness.splitlines() if "result " in line} == {"0", "1"}, text
    assert "1000000000000000" in rows["zero"]["return_witness"], text
    assert "POST return values per input: at-most-one" in text, text
    _, plain = run("--silver", source)
    assert all("return_uniqueness" not in row for row in plain.values())

# Results produced from bits need not be finite, even with finite inputs.
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "representations.cpp"
    source.write_text("""#include <pork/annotations.hpp>
#include <bit>
#include <span>
double nan_bits() {
  PORK_POST(double r, !(r > 1.0) && !(r < 1.0));
  return std::bit_cast<double>(0x7ff8000000000000ull);
}
double one() {
  PORK_POST(double r, !(r > 1.0) && !(r < 1.0));
  return 1.0;
}
float nanf_bits() {
  PORK_POST(float r, !(r > 1.0f) && !(r < 1.0f));
  return std::bit_cast<float>(0x7fc00000u);
}
double infinity_or_largest() {
  PORK_POST(double r, r >= 1.7976931348623157e308);
  return 1.7976931348623157e308;
}
int span_any(std::span<const int> s) {
  PORK_PRE(s.size() >= 2);
  PORK_POST(int r, r == s[0] || r == s[1]);
  return s[0];
}
""")
    text, rows = run("--gold", source)
    for name in ("nan_bits", "one", "nanf_bits", "infinity_or_largest", "span_any"):
        assert rows[name]["return_uniqueness"] == "multiple", text
    assert "(inputs not shown: s)" in rows["span_any"]["return_witness"], text
