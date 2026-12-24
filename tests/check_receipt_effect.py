#!/usr/bin/env python3
"""Receipts and trusted functions with a declared effect (STN-228, STN-258).

    check_receipt_effect.py <pork> <include dir> <compiler> <archiver>

A library function calls a trusted function marked PORK_EFFECT(self). Its
receipt names the trusted function with the claim as a field of its own. A
client that uses the library through the receipt is Stone only when it
trusts that function itself: the claim does not hide the name from the
receipt check. The same holds for a trusted function without the mark,
and for the trusted field the class keeps (a line `chan::Channel::h_`).
A receipt whose claim is appended to the name (the form of an older pork)
has an assumption of no known kind: the client rejects the call.
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

pork = str(Path(sys.argv[1]).resolve())
include = str(Path(sys.argv[2]).resolve())
compiler, archiver = sys.argv[3:5]
failures = []

HEADER = """#pragma once
#include <pork/annotations.hpp>
#include <string_view>
namespace chan {
class Channel {
 public:
  PORK_TRUSTED Channel();
  PORK_TRUSTED ~Channel();
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;
  PORK_TRUSTED PORK_EFFECT(self) int send(std::string_view line);
  PORK_TRUSTED int count() const;

 private:
  PORK_TRUSTED void* h_ = nullptr;
};
int report(Channel& c, std::string_view l);
int counted(const Channel& c);
}  // namespace chan
"""
LIBRARY = """#include "chan.hpp"
namespace chan {
int report(Channel& c, std::string_view l) { return c.send(l); }
int counted(const Channel& c) { return c.count(); }
}  // namespace chan
"""
CLIENT = """#include "chan.hpp"
int run(chan::Channel& c) { return chan::report(c, "x"); }
int tally(const chan::Channel& c) { return chan::counted(c); }
"""


def check(cond, what):
    if not cond:
        failures.append(what)


def run(args, cwd):
    return subprocess.run(args, cwd=cwd, text=True, capture_output=True, timeout=60)


def verdicts(out):
    found = {}
    for line in out.splitlines():
        m = re.match(r"^.*?:\d+:\d+: (.+?): ((?:stone|not-stone)\b.*)$", line)
        if m:
            found[m.group(1)] = m.group(2)
    return found


with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d / "chan.hpp").write_text(HEADER)
    (d / "chan.cpp").write_text(LIBRARY)
    (d / "app.cpp").write_text(CLIENT)
    flags = ["--", "-std=c++23", "-I", str(d), "-I", include]
    p = run([compiler, "-std=c++23", "-I", include, "-c", "chan.cpp", "-o", "chan.o"], d)
    check(p.returncode == 0, f"compile: {p.stderr}")
    p = run([archiver, "rcs", "libchan.a", "chan.o"], d)
    check(p.returncode == 0, f"archive: {p.stderr}")
    receipt = d / "libchan.receipt"
    p = run([pork, "--no-config", "--hints=no", "--color=never", f"--receipt-out={receipt}",
             f"--receipt-library={d / 'libchan.a'}", f"--receipt-header={d / 'chan.hpp'}", "chan.cpp", *flags], d)
    check(p.returncode == 0 and receipt.exists(), f"--receipt-out: exit {p.returncode}: {p.stderr}")
    text = receipt.read_text() if receipt.exists() else ""
    # The claim is a field of its own after the name (and an empty class).
    check(re.search(r"^  assuming chan::Channel::send\t\tchanges only the object", text, re.M) is not None,
          "receipt: the claim of chan::Channel::send is not a field of its own")
    check(re.search(r"^  assuming chan::Channel::count$", text, re.M) is not None,
          "receipt: no assumption of chan::Channel::count")

    def client(*trusted):
        trust = d / "app.trust"
        trust.write_text("".join(t + "\n" for t in trusted))
        p = run([pork, "--no-config", "--hints=no", "--color=never", f"--trust={trust}", f"--receipt={receipt}",
                 "app.cpp", *flags], d)
        return verdicts(p.stdout + p.stderr)

    v = client()
    check(v.get("run", "").startswith("not-stone") and
          "assumes 'chan::Channel::send', which is not trusted here" in v.get("run", ""),
          f"run without trust: {v.get('run')!r}")
    check(v.get("tally", "").startswith("not-stone") and
          "assumes 'chan::Channel::count', which is not trusted here" in v.get("tally", ""),
          f"tally without trust: {v.get('tally')!r}")
    # The trusted field the functions rely on needs the client's trust too
    # (STN-257): without it, trusting the function is not enough.
    field = "chan::Channel::h_"
    v = client("chan::Channel::count")
    check(v.get("tally", "").startswith("not-stone") and
          "assumes 'trusted field chan::Channel::h_', which is not trusted here" in v.get("tally", ""),
          f"tally trusting count, not the field: {v.get('tally')!r}")
    v = client("chan::Channel::count", field)
    check(v.get("run", "").startswith("not-stone"), f"run trusting another function: {v.get('run')!r}")
    check(v.get("tally", "").startswith("stone"), f"tally trusting count: {v.get('tally')!r}")
    v = client("chan::Channel::send", field)
    check(v.get("run", "").startswith("stone") and "receipt libchan.a" in v.get("run", ""),
          f"run trusting send: {v.get('run')!r}")
    v = client("chan::*")
    check(v.get("run", "").startswith("stone"), f"run trusting chan::*: {v.get('run')!r}")

    # A receipt in the form an older pork wrote, with the claim appended to
    # the name: an assumption of no known kind, rejected even when the
    # client trusts the function (unknown is rejected).
    old_form = re.sub(r"^(  assuming chan::Channel::send)\t\t(.*)$", r"\1 (\2)", text, flags=re.M)
    check(old_form != text, "receipt: no claim line to rewrite")
    receipt.write_text(old_form)
    for trusted in [(), ("chan::Channel::send", field)]:
        v = client(*trusted)
        check(v.get("run", "").startswith("not-stone") and
              "assumes 'chan::Channel::send (changes only the object" in v.get("run", "") and
              "which is of no kind this run knows" in v.get("run", ""),
              f"run with an old-form receipt, trusting {trusted}: {v.get('run')!r}")
        check(v.get("tally", "").startswith("not-stone"),
              f"tally with an old-form receipt: {v.get('tally')!r}")

for f in failures:
    print("FAIL", f)
print("PASS" if not failures else f"{len(failures)} failures")
sys.exit(1 if failures else 0)
