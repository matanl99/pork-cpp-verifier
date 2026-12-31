"""Measure the examples in docs/loops.md. Run from a build of this checkout."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SPAN = "std::span<const unsigned> v"
READ = """
unsigned step(unsigned a, unsigned x) {
  PORK_POST(unsigned r, r == (a ^ x));
  return a ^ x;
}
unsigned clear_acc(unsigned a) {
  PORK_POST(unsigned r, r == 0);
  return 0;
}
"""


def examples():
    # Keep one translation unit per form: no hidden cost from the other cases.
    for name, header, arg in [
        ("vector", "vector", "const std::vector<unsigned>& v"),
        ("array", "array", "const std::array<unsigned, 16>& v"),
        ("span", "span", SPAN),
        ("string", "string", "const std::string& v"),
        ("view", "string_view", "std::string_view v"),
    ]:
        update = "a += (x == 'a');" if name in {"string", "view"} else "a ^= x;"
        yield name, header, arg, "for (auto x : v) " + update, ""
    for name, body in [
        ("index", "for (std::size_t i=0; i<v.size(); ++i) a ^= v[i];"),
        ("last", "if (n) for (std::size_t i=0; i<=n-1; ++i) a ^= v[i];"),
        ("ne", "for (std::size_t i=0; i!=n; ++i) a ^= v[i];"),
        ("stride", "for (std::size_t i=0; i<n; i+=2) a ^= v[i];"),
        ("offset", "for (std::size_t i=3; i<n; ++i) a ^= v[i];"),
        ("while", "std::size_t i=0; while (i<n) { a ^= v[i]; ++i; }"),
        ("do", "if (!n) return 0; std::size_t i=0; do { a ^= v[i]; ++i; } while (i<n);"),
        ("reverse", "for (std::size_t i=n; i>0; --i) a ^= v[i-1];"),
        ("difference", "for (std::size_t i=0; n-i>0; ++i) a ^= v[i];"),
        ("break", "for (auto x : v) if (x==7) { a=1; break; }"),
        ("return", "for (auto x : v) if (x==7) return 1;"),
        ("exits", "for (auto x : v) { if (x==7) return 1; if (x==8) break; }"),
        ("nested", "for (auto x : v) for (unsigned j=0; j<3; ++j) a ^= x+j;"),
        ("iterator", "for (auto p=v.begin(); p!=v.end(); ++p) a ^= *p;"),
        ("counter", "for (std::size_t i=0; i<n; ++i) { a ^= v[i]; if (v[i]) ++i; }"),
        ("bound", "for (std::size_t i=0; i<n; ++i) { a ^= v[i]; --n; }"),
        ("read", "std::size_t n=1; for (std::size_t i=0; i<n && i<v.size(); ++i) n=v[i]; a=n;"),
        ("split", "const auto h=v.size()/2; for (std::size_t i=0; i<h; ++i) a ^= v[i]; "
                  "for (std::size_t i=h; i<v.size(); ++i) a ^= v[i];"),
        ("block", "std::size_t i=0; for (; i+2<=v.size(); i+=2) a ^= v[i]^v[i+1]; "
                  "for (; i<v.size(); ++i) a ^= v[i];"),
    ]:
        if name in {"last", "ne", "stride", "offset", "while", "do", "reverse", "difference", "counter", "bound"}:
            body = "std::size_t n=v.size(); " + body
        yield name, "span", SPAN, body, ""
    yield "signed", "cstddef", "int n", "for (int i=0; i<n; ++i) a ^= i;", ""
    yield "positions", "span", SPAN, (
        "for (const unsigned* p=v.data(); p!=v.data()+v.size(); ++p) a ^= *p;"), ""
    yield "pointer", "cstddef", "const unsigned* p, const unsigned* e", "for (; p!=e; ++p) a ^= *p;", ""
    yield "zip", "span", SPAN + ", std::span<const unsigned> w", (
        "for (std::size_t i=0; i<v.size() && i<w.size(); ++i) a ^= v[i]^w[i];"), ""
    yield "input", "iostream", "", "unsigned x=0; while (std::cin >> x) a=step(a,x);", READ
    yield "commands", "iostream", "", (
        "unsigned x=0; while (std::cin >> x) { if (x) a=step(a,x); else a=clear_acc(a); }"), READ
    yield "helper", "span", SPAN, "for (auto x : v) a=combine(a,x);", (
        "unsigned combine(unsigned a, unsigned x) { return a ^ x; }")
    yield "algorithm", "vector", "const std::vector<unsigned>& v", (
        "a=std::count(v.begin(),v.end(),7u);"), "#include <algorithm>"
    yield "array_find", "array", "const std::array<unsigned,16>& v", (
        "a=std::find(v.begin(),v.end(),7u)!=v.end();"), "#include <algorithm>"
    yield "limit", "cstddef", "unsigned n", "while (n>0) { a ^= n; --n; }", ""


def program(case, diamond):
    name, header, args, body, helper = case
    source = f"#include <{header}>\n#include <pork/annotations.hpp>\n{helper}\n"
    if diamond:
        reference = "for (auto x : v) a ^= x;" if name in {"block", "split", "reverse"} else body
        source += f"unsigned baseline({args}) {{ unsigned a=0; {reference} return a; }}\n"
        source += "PORK_EQUIVALENT(baseline) "
    return source + f"unsigned probe({args}) {{ unsigned a=0; {body} return a; }}\n"


def measure(pork, case, bound, diamond, work):
    src, stats, rows = (work / f for f in ("probe.cpp", "usage", "rows.jsonl"))
    src.write_text(program(case, diamond))
    rows.unlink(missing_ok=True)
    args = ["/usr/bin/time", "-f", "%e %M", "-o", stats, pork,
            "--diamond" if diamond else "--silver", "--no-config", "--no-silver-cache",
            "--silver-induction-stats", f"--silver-cache={work}/cache", f"--vector-bound={bound}",
            f"--verdicts-out={rows}", src, "--", "-std=c++23", f"-I{ROOT / 'include'}"]
    r = subprocess.run(args, text=True, capture_output=True, cwd=work)
    if r.returncode or not rows.exists():
        raise RuntimeError(f"{case[0]}: {r.stdout}\n{r.stderr}")
    row = next(x for x in map(json.loads, rows.read_text().splitlines()) if "event" not in x and x["name"] == "probe")
    seconds, rss = stats.read_text().split()
    match = re.search(r"induction: (\d+) of (\d+).*?(\d+) retried", r.stderr)
    return dict(case=case[0], bound=bound, mode="diamond" if diamond else "silver",
                seconds=seconds, mib=round(int(rss)/1024), stats=match.groups() if match else None,
                verdict=row, stdout=r.stdout, stderr=r.stderr)


def table(data):
    for case in examples():
        if case[0] not in data:
            continue
        rows = data[case[0]]
        print("| " + case[0] + " | " + " | ".join(f"{r['seconds']} / {r['mib']}" for r in rows) + " |")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pork", type=Path)
    parser.add_argument("log", type=Path, help="new JSON Lines file with raw results")
    parser.add_argument("cases", nargs="*", help="case names, default all")
    args = parser.parse_args()
    unknown = set(args.cases) - {case[0] for case in examples()}
    if unknown:
        parser.error(f"unknown examples: {', '.join(sorted(unknown))}")
    data = {}
    with tempfile.TemporaryDirectory() as tmp, args.log.open("x") as log:
        for case in examples():
            name = case[0]
            if args.cases and name not in args.cases:
                continue
            data[name] = []
            for bound, diamond in [(8, False), (16, False), (64, False), (16, True)]:
                result = measure(args.pork.resolve(), case, bound, diamond, Path(tmp))
                print(json.dumps(result), file=log, flush=True)
                if not diamond:
                    data[name].append(result)
    table(data)


if __name__ == "__main__":
    main()
