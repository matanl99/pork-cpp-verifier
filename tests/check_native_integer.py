"""Standalone eligibility and generated obligations. No solver verdicts here."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

driver = Path(sys.argv[1]).resolve()

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "decl.hpp").write_text("int declared(int);\ninline int in_header(int v){return v;}\n")
    (root / "defs.hpp").write_text("#define OP +\n")
    (root / "body.inc").write_text("return x OP y;\n")
    (root / "plain.inc").write_text("return x;\n")
    (root / "op.inc").write_text("+\n")
    (root / "empty.inc").write_text("")
    (root / "one.bin").write_bytes(b"7")
    src = root / "case.cpp"
    src.write_text("""
#include "decl.hpp"
#include "defs.hpp"
int inc_body(int x, int y) {
#include "body.inc"
}
int inc_plain(int x) {
#include "plain.inc"
}
int inc_op(int x, int y) { return x
#include "op.inc"
y; }
int inc_empty(int x) {
#include "empty.inc"
return x; }
int pragma_body(int x) {
#pragma STDC FP_CONTRACT OFF
return x; }
int embedded(int x) { return x +
#embed "one.bin"
; }
int conditional(int x) { return x
#ifdef FLAG
+ 1
#else
- 1
#endif
; }
int digraph(int x) {
%:define HERE 2
return x; }
int unused_define(int x) {
#define UNUSED 4
return x; }
int marker_comment(int x) { /* #ifdef FLAG */ return x; }
#define EMPTY
int declared(int x) { return x; }
[[nodiscard]] int attributed(int n) { return n; }
using Number = int;
Number named_result(int x) { return x; }
int named_param(Number x) { return x; }
int alias(int x) { return x; }
int grouped(int x, int y) { return (x % 100) + (y % 100); }
int intermediate(int x) { return (x + 1) * 0; }
int quotient(int x, int y) { return x/y; }
int bits(int x, int y) { return x & y; }
int ignored(int x) { return EMPTY x; }
int macro(int x) { return x / DEN; }
int bad_short(short n) { return n; }
int mixed(int x) { return x + 1u; }
int hidden(int x) { return (x++, x); }
int caller(int x) { return alias(x); }
int branch(int x) { if(x) return x; return 0; }
int reference(int& x) { return x; }
int global;
int outside(int x) { return x + global; }
int default_arg(int x=1) { return x; }
int zero() { return 1; }
int nine(int,int,int,int,int,int,int,int,int) { return 1; }
struct S { int get(int x) const { return x; } };
""")

    def plans(*flags):
        result = subprocess.run([driver, src, "-std=c++23", "-DDEN=2", *flags],
                                capture_output=True, text=True, timeout=20)
        assert result.returncode == 0, result.stderr
        return {r["name"]: r for r in map(json.loads, result.stdout.splitlines()) if "event" not in r}

    rows = plans()
    good = {"marker_comment", "alias", "grouped", "intermediate", "quotient", "bits"}
    assert {k for k, v in rows.items() if "id" in v} == good, rows.keys()
    for name in ("named_result", "named_param", "declared", "in_header", "attributed", "ignored", "macro", "bad_short", "mixed",
                 "hidden", "caller", "branch", "reference", "outside", "default_arg", "zero", "nine", "S::get"):
        assert rows[name]["reason"], rows[name]
    for name in ("inc_body", "inc_plain", "inc_op", "inc_empty", "pragma_body",
                 "embedded", "conditional", "digraph", "unused_define"):
        assert rows[name]["reason"] == "source_directive", rows[name]
    assert plans("-DFLAG")["conditional"]["reason"] == "source_directive"
    assert rows["ignored"]["reason"] == rows["macro"]["reason"] == "macro"
    for name in good:
        row = rows[name]
        for kind in ("safety", "reach"):
            q = row[kind]
            assert q["markers"] and "#include" not in q["program"]
            assert q["program"].count(" = nondet_pork_int_") == row["arity"]
            for m in q["markers"]:
                assert row["id"] in m["label"]
                assert m["label"] in q["program"].splitlines()[m["line"] - 1]
        assert len(row["reach"]["markers"]) == 1
        assert "assert(false," in row["reach"]["program"]
    assert len(rows["grouped"]["safety"]["markers"]) == 4
    code = rows["intermediate"]["safety"]["program"]
    assert code.index("static_cast<long long>(a0) + 1") < code.index("a0 + 1;") < code.index("t1 * 0;")
    assert "-2147483648LL" in rows["quotient"]["safety"]["program"]
    assert plans("-fwrapv")["alias"]["reason"] == "language_mode"
    assert plans("-ftrapv")["alias"]["reason"] == "language_mode"
    for flag in ("-fpack-struct", "-fshort-enums"):
        assert plans(flag)["alias"]["reason"] == flag
    assert plans("-std=c++20")["alias"]["reason"] == "language_mode"
    assert plans("--target=aarch64-linux-gnu")["alias"]["reason"] == "target"
    assert plans("-O2")["grouped"]["id"] == rows["grouped"]["id"]
    src.write_text("int grouped(int x,int y) {return (x%100)-(y%100);}\n")
    assert plans()["grouped"]["id"] != rows["grouped"]["id"]
