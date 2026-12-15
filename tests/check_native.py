#!/usr/bin/env python3
"""Run pork's C translation and the C++ original side by side, natively.

The equivalence check (check_equivalence.py) compares the two with ESBMC,
whose C++ front end and std models are its own. This check runs them for
real: the C program built with gcc (as pork's fuzz pass builds it,
contracts/pork_fuzz.h), the original with g++ against libstdc++, with UBSan,
ASan and _GLIBCXX_ASSERTIONS. For each C program a driver makes inputs with
pork_harness's own declarations and assumptions (random bytes from the
nondet functions; an assumption that fails rejects the inputs), fills the C++
arguments as the equivalence check does, calls the C version and then the
original, and compares the result and every T& argument.

The comparison holds where the C version is defined: a failing check in the
C program (__CPROVER_assert) rejects the inputs before the original runs.
So a sanitizer report or a C++ exception in the original after the C
version passed is a finding too.

Outcomes per function:
  same        N inputs, no difference
  DIFFERENT   a difference; the inputs follow (hex, one value per nondet call,
              the bytes of the value), and --replay repeats them; so do the
              inputs check_equivalence.py takes from an ESBMC counterexample
  crashed     the original failed (sanitizer, exception, signal) where the C
              version passed
  no-input    every input was rejected (assumptions too narrow for random bytes)
  unbuilt     the driver does not build (types the conversion lacks, overloads)
  unproved-contract
              the original breaks the contract of a function called through
              it, and pork does not prove that contract (as pork says)
  trusted     as in check_equivalence.py: an abstraction, not compared (a
              function called through its contract is compared: the stub
              calls the original and checks its values against the contract)
  error       pork wrote no C programs

Usage:
  check_native.py <pork> <file.cpp>... [--samples N] [--seed N]
                  [--vector-bound N] [--keep DIR] [--only NAME]
  check_native.py <pork> <file.cpp> --only NAME --replay HEX,HEX,...
Status 1 on DIFFERENT or crashed, 2 on error or when nothing was compared.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check_equivalence as eqv  # noqa: E402

ROOT = HERE.parent
FUZZ_H = ROOT / "contracts" / "pork_fuzz.h"

# Before the header (C program without function bodies) and the original.
NATIVE_COMPAT = r"""// pork: the C translation's declarations and the original, natively (check_native.py).
#include <cmath>
#include <math.h>
#include <cstring>
#define _Bool bool
extern "C" {
#include "PORK_FUZZ_H"
}
#include <deque>
#include <span>
#include <vector>
void pork_eq_differs(const char* what);
#define PORK_EQ_ASSERT(c, msg) do { if (!(c)) pork_eq_differs(msg); } while (0)
// Larger inputs than random bytes should give (model B allows up to 2^63
// elements): rejected, not allocated.
#define PORK_EQ_TOO_BIG(n) ((n) > 4096ul)
#define PORK_EQ_SPAN
namespace pork_eq {
std::vector<void (*)()>& pork_eq_releases() { static std::vector<void (*)()> r; return r; }
template <class T> std::deque<std::vector<T>>& pork_eq_keep() {
  static std::deque<std::vector<T>> keep;
  static bool registered = (pork_eq_releases().push_back([] { keep.clear(); }), true);
  (void)registered;
  return keep;
}
void pork_eq_release() { for (auto f : pork_eq_releases()) f(); }
}  // namespace pork_eq
"""

DRIVER = r"""
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

namespace {
struct pork_rejected {};
struct pork_difference { const char* what; };

std::uint64_t pork_state = 88172645463325252ull;
std::uint64_t pork_next() {
  pork_state ^= pork_state >> 12;
  pork_state ^= pork_state << 25;
  pork_state ^= pork_state >> 27;
  return pork_state * 2685821657736338717ull;
}
// As contracts/pork_fuzz_rt.c: a mode per input (mostly zero bytes with a
// share that varies, small words, all zero), so that sizes stay small.
unsigned pork_zero_permille = 900;
int pork_small_words = 0, pork_all_zero = 0;
std::vector<std::string> pork_values;   // this input, one hex string per nondet call
std::vector<std::string> pork_replay;   // --replay
std::size_t pork_replay_at = 0;

void pork_record(const void* p, unsigned long n) {
  static const char* hex = "0123456789abcdef";
  const unsigned char* b = static_cast<const unsigned char*>(p);
  std::string s;
  for (unsigned long i = 0; i < n; ++i) { s += hex[b[i] >> 4]; s += hex[b[i] & 15]; }
  pork_values.push_back(s);
}

bool pork_from_replay(void* p, unsigned long n) {
  if (pork_replay.empty()) return false;
  unsigned char* b = static_cast<unsigned char*>(p);
  std::memset(b, 0, n);
  if (pork_replay_at < pork_replay.size()) {
    const std::string& s = pork_replay[pork_replay_at++];
    for (unsigned long i = 0; i < n && 2 * i + 1 < s.size(); ++i)
      b[i] = static_cast<unsigned char>(std::stoul(s.substr(2 * i, 2), nullptr, 16));
  }
  return true;
}
}  // namespace

extern "C" void pork_fz_fill(void* p, unsigned long n) {
  if (!pork_from_replay(p, n)) {
    unsigned char* b = static_cast<unsigned char*>(p);
    if (pork_all_zero) {
      std::memset(b, 0, n);
    } else if (pork_small_words) {
      for (unsigned long i = 0; i < n; i += 8) {
        std::uint64_t v = pork_next() % 2 ? pork_next() % 65 : 0;
        std::memcpy(b + i, &v, n - i < 8 ? n - i : 8);
      }
    } else {
      for (unsigned long i = 0; i < n; ++i) {
        unsigned r = unsigned(pork_next() % 1000);
        b[i] = r < pork_zero_permille ? 0
             : r < pork_zero_permille + (1000 - pork_zero_permille) / 4 ? 0xff
             : static_cast<unsigned char>(pork_next());
      }
    }
  }
  pork_record(p, n);
}

// A float, double or long double (n bytes): its own bytes when replayed
// (ESBMC's counterexamples are bit-exact), else as pork_fz_double.
extern "C" double pork_fz_double(void);
extern "C" void pork_eq_real(void* p, unsigned long n) {
  if (!pork_from_replay(p, n)) {
    double d = pork_fz_double();
    pork_values.pop_back();
    if (n == sizeof(float)) { float f = float(d); std::memcpy(p, &f, n); }
    else if (n == sizeof(double)) std::memcpy(p, &d, n);
    else { long double l = d; std::memcpy(p, &l, n); }
  }
  pork_record(p, n);
}

extern "C" double pork_fz_double(void) {
  double d;
  if (!pork_from_replay(&d, sizeof d)) {
    static const double pick[] = {0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 2.0, 1e-9, 1e9, -1e9, 3.14159, 1e-40};
    switch (pork_next() % 3) {
      case 0: d = pick[pork_next() % (sizeof pick / sizeof pick[0])]; break;
      case 1: d = (double(std::int64_t(pork_next() % 2001)) - 1000.0) / 8.0; break;
      default: { std::uint64_t u = pork_next(); std::memcpy(&d, &u, sizeof d); }
    }
  }
  pork_record(&d, sizeof d);
  return d;
}

// The C version's checks: a marker of reachability is no check; any other
// failing check means the C version is not defined for this input.
extern "C" void pork_fz_assert(int c, const char* msg) {
  if (!c && std::strncmp(msg, "pork: reached ", 14) != 0) throw pork_rejected{};
}
extern "C" void pork_fz_reject(void) { throw pork_rejected{}; }
void pork_eq_differs(const char* what) { throw pork_difference{what}; }

static void pork_print_input() {
  std::printf("input");
  for (std::size_t i = 0; i < pork_values.size(); ++i) std::printf("%s%s", i ? "," : " ", pork_values[i].c_str());
  std::printf("\n");
}

int main(int argc, char** argv) {
  unsigned long samples = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 1000;
  pork_state ^= argc > 2 ? std::strtoull(argv[2], nullptr, 10) * 0x9e3779b97f4a7c15ull : 0;
  if (argc > 3) {
    std::string all = argv[3];
    for (std::size_t at = 0; at <= all.size();) {
      std::size_t end = all.find(',', at);
      if (end == std::string::npos) end = all.size();
      pork_replay.push_back(all.substr(at, end - at));
      at = end + 1;
    }
    samples = 1;
  }
  unsigned long ran = 0, rejected = 0, attempts = 0, limit = samples * 500 + 1000;
  while (ran < samples && attempts++ < limit) {
    switch (pork_next() % 4) {
      case 0: pork_all_zero = 0; pork_small_words = 1; break;
      case 1: pork_all_zero = attempts % 64 == 1; pork_small_words = 0; break;
      default: pork_all_zero = 0; pork_small_words = 0; pork_zero_permille = 500 + unsigned(pork_next() % 500);
    }
    pork_values.clear();
    pork_replay_at = 0;
    pork_eq::pork_eq_release();
    try {
      pork_eq_sample();
      ++ran;
    } catch (const pork_rejected&) {
      ++rejected;
      if (!pork_replay.empty()) break;
    } catch (const pork_difference& d) {
      std::printf("difference %s\n", d.what);
      pork_print_input();
      std::printf("inputs %lu rejected %lu\n", ran, rejected);
      return 1;
    } catch (const std::exception& e) {
      std::printf("crashed the original threw: %s\n", e.what());
      pork_print_input();
      return 3;
    }
  }
  std::printf("inputs %lu rejected %lu\n", ran, rejected);
  return 0;
}
"""


def header_of(c_text):
    """The C program without function bodies: types, macros and prototypes,
    for the driver (g++), which links the functions from gcc's object. A
    static function is left out; a function body becomes `;`."""
    out, i, n, start = [], 0, len(c_text), 0
    while i < n:
        ch = c_text[i]
        if ch in "\"'":
            j = i + 1
            while j < n and c_text[j] != ch:
                j += 2 if c_text[j] == "\\" else 1
            i = j + 1
            continue
        if c_text.startswith("//", i) or (ch == "#" and (i == 0 or c_text[i - 1] == "\n")):
            j = c_text.find("\n", i)
            i = n if j < 0 else j + 1
            continue
        if c_text.startswith("/*", i):
            j = c_text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            continue
        if ch == "{":
            head = c_text[start:i]
            # The declaration's own text, after the last preprocessor line.
            decl = "\n".join(l for l in head.splitlines() if not l.lstrip().startswith("#"))
            if re.search(r"\)\s*$", decl):
                depth, j = 0, i
                while j < n:  # the body: skip to its closing brace
                    c = c_text[j]
                    if c in "\"'":
                        k = j + 1
                        while k < n and c_text[k] != c:
                            k += 2 if c_text[k] == "\\" else 1
                        j = k + 1
                        continue
                    if c == "#" and c_text[j - 1] == "\n":
                        k = c_text.find("\n", j)
                        j = n if k < 0 else k
                        continue
                    depth += c == "{"
                    depth -= c == "}"
                    j += 1
                    if depth == 0:
                        break
                out.append(c_text[start:i] if not re.search(r"\bstatic\b", decl) else
                           "\n" + "\n".join(l for l in head.splitlines() if l.lstrip().startswith("#")) + "\n")
                if not re.search(r"\bstatic\b", decl):
                    out.append(";\n")
                i = start = j
                continue
            # A struct or an initializer: keep it whole.
            depth, j = 0, i
            while j < n:
                depth += c_text[j] == "{"
                depth -= c_text[j] == "}"
                j += 1
                if depth == 0:
                    break
            i = j
            continue
        if ch == ";":
            out.append(c_text[start:i + 1])
            i = start = i + 1
            continue
        i += 1
    out.append(c_text[start:])
    return "".join(out)


def nondet_definitions(c_text):
    """As FuzzReachProver::nondetDefinitions: each __VERIFIER_nondet_ function
    gets random bytes (contracts/pork_fuzz.h)."""
    seen, out = set(), []
    for line in c_text.splitlines():
        line = line.strip()
        at = line.find("__VERIFIER_nondet_")
        if at <= 0 or not line.endswith("(void);") or "=" in line:
            continue
        t = line[:at].strip()
        name = re.match(r"\w+", line[at:]).group(0)
        if not t or name in seen:
            continue
        seen.add(name)
        if t in ("_Bool", "bool"):
            out.append(f"{t} {name}(void) {{ unsigned char b; pork_fz_fill(&b, 1); return b & 1; }}")
        elif t in ("float", "double", "long double"):
            out.append(f"{t} {name}(void) {{ {t} r; pork_eq_real(&r, sizeof r); return r; }}")
        else:
            out.append(f"{t} {name}(void) {{ {t} r; pork_fz_fill(&r, sizeof r); return r; }}")
    return "void pork_eq_real(void* p, unsigned long n);\n" + "\n".join(out) + "\n"


# Model B's inputs (PORK_VB_INPUT) malloc their size, up to 2^63 elements:
# a failed malloc is a rejected input (the harness assumes data != 0), not
# an ASan abort. The harness never frees them, and rejected inputs leave
# their allocations: no leak check.
ENV = dict(os.environ, ASAN_OPTIONS="allocator_may_return_null=1:detect_leaks=0",
           UBSAN_OPTIONS="print_stacktrace=1")


def run(cmd, timeout):
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, env=ENV)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        return None, "", "timeout"


def build(c_file, src, c_text, contracts, stubs=()):
    """(program, name, None) or (None, name, why). With stubs, c_file and
    c_text are the copy whose contract stubs call the original
    (check_equivalence.with_contracts)."""
    stem = c_file.with_suffix("")
    header = stem.with_suffix(".native.h")
    header.write_text(header_of(c_text))
    prelude = NATIVE_COMPAT.replace("PORK_FUZZ_H", str(FUZZ_H))
    harness, name, why = eqv.make_harness(c_file, src, c_text, native=(prelude, header), stubs=stubs)
    if harness is None:
        return None, name, why
    cpp = stem.with_suffix(".native.cpp")
    cpp.write_text(harness + DRIVER)
    csrc = stem.with_suffix(".native.c")
    csrc.write_text(f'#include "{c_file}"\n' + nondet_definitions(c_text))
    obj, exe = stem.with_suffix(".native.o"), stem.with_suffix(".native")
    status, _, err = run(["gcc", "-std=gnu11", "-O1", "-g", "-fwrapv", "-fno-strict-aliasing", "-fexceptions", "-w",
                          "-include", str(FUZZ_H), "-c", str(csrc), "-o", str(obj)], 120)
    if status != 0:
        return None, name, "gcc: " + first_error(err)
    extra = [str(contracts)] if contracts else []
    status, _, err = run(["g++", "-std=c++23", "-O1", "-g", "-w", "-D_GLIBCXX_ASSERTIONS",
                          "-fsanitize=undefined,address", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
                          f"-I{ROOT / 'include'}", str(cpp), str(obj), *extra, "-o", str(exe)], 300)
    if status != 0:
        return None, name, "g++: " + first_error(err)
    return exe, name, None


def first_error(err):
    m = re.search(r"error: (.*)", err)
    return (m.group(1) if m else " ".join(err.split())[-200:] or "failed").strip()[:200]


def compare(exe, samples, seed, replay=None):
    """(outcome, detail)."""
    args = [str(exe), str(samples), str(seed)] + ([replay] if replay else [])
    status, out, err = run(args, 120)
    if status is None:
        return "crashed", "no answer within 120 s"
    m = re.search(r"^inputs (\d+) rejected (\d+)$", out, re.M)
    if status == 1 and "difference " in out:
        return "DIFFERENT", out.strip()
    if status == 0 and m:
        if int(m.group(1)) == 0:
            return "no-input", f"{m.group(2)} inputs rejected"
        return "same", f"{m.group(1)} inputs, {m.group(2)} rejected"
    report = re.search(r"(runtime error: .*|ERROR: AddressSanitizer: [^\n]*|terminate called[^\n]*)", err)
    detail = out.strip() if out.strip().startswith("crashed") else (report.group(1) if report else f"exit {status}")
    return "crashed", detail[:400]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pork")
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--samples", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=7813)
    ap.add_argument("--vector-bound", type=int, default=3)
    ap.add_argument("--keep", help="keep the C programs and drivers here")
    ap.add_argument("--only", help="only functions of this name")
    ap.add_argument("--replay", help="the inputs of a DIFFERENT (with --only)")
    opts = ap.parse_args()
    for tool in ("gcc", "g++"):
        if shutil.which(tool) is None:
            print(f"{tool} not found")
            return 77

    work = Path(opts.keep) if opts.keep else Path(tempfile.mkdtemp(prefix="pork-native-"))
    work.mkdir(parents=True, exist_ok=True)
    counts = {}
    for src in map(Path, opts.sources):
        src = src.resolve()
        cdir = work / src.stem / "c"
        shutil.rmtree(cdir, ignore_errors=True)
        cdir.mkdir(parents=True)
        why = eqv.generate(opts.pork, src, cdir, opts.vector_bound)
        if why:
            counts["error"] = counts.get("error", 0) + 1
            print(f"{'error':9} {src.name}: {why}")
            continue
        contracts = src.with_suffix(".contracts.c") if src.with_suffix(".contracts.c").exists() else None
        for c_file in sorted(cdir.glob("*.c"), key=lambda p: (len(p.name), p.name)):
            if ".native" in c_file.name or c_file.name.endswith(".contract.c"):
                continue
            c_text = c_file.read_text()
            h = eqv.HARNESS.search(c_text)
            t = eqv.TARGET.search(h.group(1)) if h else None
            if opts.only and (t is None or eqv.cpp_name(t.group(2)) != opts.only):
                continue
            c_file, c_text, stubs = eqv.through_originals(c_file)
            exe, name, why = build(c_file, src, c_text, contracts, stubs)
            if name is None:
                continue  # no function (the reachability version, a self-test of preconditions)
            if exe is None:
                verdict = "trusted" if why and why.startswith("calls ") else "unbuilt"
                detail = why
            else:
                verdict, detail = compare(exe, opts.samples, opts.seed, opts.replay)
                verdict, name, detail = eqv.judge_contracts(verdict, name, detail, stubs, opts)
            counts[verdict] = counts.get(verdict, 0) + 1
            print(f"{verdict:9} {src.name}: {name}" + (f"  ({detail})" if verdict not in ("DIFFERENT",) else ""))
            if verdict == "DIFFERENT":
                print("    " + detail.replace("\n", "\n    "))
            sys.stdout.flush()
    compared = sum(counts.get(k, 0) for k in ("same", "DIFFERENT", "crashed", "unproved-contract"))
    print(f"summary: compared {compared}" + "".join(f", {k} {v}" for k, v in sorted(counts.items())))
    if opts.keep is None:
        shutil.rmtree(work, ignore_errors=True)
    if counts.get("DIFFERENT") or counts.get("crashed"):
        return 1
    return 2 if counts.get("error") or not compared else 0


if __name__ == "__main__":
    sys.exit(main())
