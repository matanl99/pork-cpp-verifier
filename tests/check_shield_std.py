"""SHD-15, SHD-16: a product that links the standard library statically.

A C product calls strlen, trusted by a trust file: the C library's startup
and archive members are listed, not counted, and the verdict names the
library and its version. A call the analysis did not see gives no level."""
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"
pork = Path(sys.argv[1]).resolve()


def command(*args, expected=0):
    p = subprocess.run(args, cwd=root, text=True, capture_output=True, timeout=300)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    return p.stdout


def build(name, expected=0, **plan):
    path = root / (name + ".json")
    path.write_text(json.dumps(plan))
    return subprocess.run([sys.executable, "-I", builder, name, "--build", path, "--pork", pork],
                          cwd=root, text=True, capture_output=True, timeout=300)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "trust.txt").write_text("strlen\n")
    (root / "main.c").write_text("""int length(const char* s);
int main(void) { return length("hello") - 5; }
""")
    (root / "length.c").write_text("""#include <string.h>
int length(const char* s) { return (int)strlen(s); }
""")
    p = build("out", sources=["main.c", "length.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    # The product runs: the C library's startup calls main.
    assert subprocess.run([root / "out/product"]).returncode == 0
    inventory = json.loads((root / "out/inventory.json").read_text())
    # main's call of length (another unit of the product) is no library call.
    assert inventory["units"]["unit1.o"]["calls"] == {}, inventory["units"]
    assert inventory["units"]["unit2.o"]["calls"] == {"length": ["strlen"]}, inventory["units"]
    assert "-disable-llvm-passes" not in inventory["flags"], inventory["flags"]
    std = inventory["std"]
    assert std["library"] == "glibc" and re.fullmatch(r"glibc \d+\.\d+", std["versions"][0]), std
    assert any("libc.a(" in m for m in std["members"]), std["members"][:5]

    report = json.loads(command(pork, "--shield=out", "--trust=trust.txt", "--shield-json"))
    assert report["level"] == "stone", report
    assert report["std"]["functions"] == [{"name": "strlen", "callers": ["length"]}], report["std"]
    assert report["std"]["versions"] == std["versions"], report["std"]
    assert report["trust_files"][0]["file"] == "trust.txt" and len(report["trust_files"][0]["sha256"]) == 64
    assert report["external"] == ["crt1.o, crti.o, crtbeginT.o, crtend.o, crtn.o (C library startup and exit)"]
    text = command(pork, "--shield=out", "--trust=trust.txt").splitlines()
    line = f"Shield: stone, 1 library function, assuming {std['versions'][0]}"
    assert text[0] == line and text[-1] == line, text
    assert "  library function: strlen (called by length)" in text, text

    # Without the trust line the analysis rejects the call: no level.
    report = json.loads(command(pork, "--shield=out", "--shield-json", expected=1))
    assert report["level"] is None, report

    # What the compiler emits for the language is covered (class 4): a
    # struct copy (memcpy) and 128-bit division (__divti3). A call it emits
    # that the list does not name (the conversion __fixdfti) gives no
    # level, named with its function.
    (root / "main.c").write_text("""struct Big { char a[256]; };
struct Big copy(struct Big b) { return b; }
__int128 quotient(__int128 a, __int128 b) { return b == 0 ? 0 : a / (b == -1 ? 1 : b); }
__int128 widen(double d) { return d > -1e18 && d < 1e18 ? (__int128)d : 0; }
int main(void) { struct Big b = {{0}}; return copy(b).a[0] + (int)quotient(4, 2) - 2 + (int)widen(0.0); }
""")
    p = build("emitted", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=emitted", "--shield-json", expected=1))
    rows = {r["name"]: r for r in report["functions"]}
    assert report["level"] is None and rows["widen"]["uncovered"] == ["__fixdfti"], rows
    assert "uncovered" not in rows["copy"] and "uncovered" not in rows["quotient"], rows
    text = command(pork, "--shield=emitted", expected=1)
    assert "    calls __fixdfti, which the analysis of widen did not see (SHD-15)" in text, text

    # A trusted function's library calls are vouched for with it (SHD-6).
    (root / "main.c").write_text("""#include <string.h>
#include <pork/annotations.h>
PORK_TRUSTED int length(const char* s) { return (int)strlen(s); }
int main(void) { return length("hello") - 5; }
""")
    p = build("trusted", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=trusted", "--shield-json"))
    assert report["level"] == "stone" and report["trusted"]["functions"] == ["length"], report

    # The product's own objects run nothing before main (SHD-16).
    (root / "main.c").write_text("""__attribute__((constructor)) static void early(void) {}
int main(void) { return 0; }
""")
    p = build("ctor", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode != 0 and "static initialisation" in p.stderr, p.stderr

    # A plan without a library keeps today's profile.
    (root / "main.c").write_text("int main(void) { return 0; }\n")
    p = build("plain", sources=["main.c"], language="c11")
    assert p.returncode == 0, p.stderr
    plain = json.loads((root / "plain/inventory.json").read_text())
    assert "std" not in plain and "-disable-llvm-passes" in plain["flags"], plain
    assert command(pork, "--shield=plain").splitlines()[0] == "Shield: stone"

    # C++ with libstdc++: a call of a library function (std::strlen,
    # trusted) is covered; instances of std templates in the product's own
    # objects are not supported yet and give no build.
    (root / "trust_cxx.txt").write_text("std::strlen\n")
    (root / "main.cpp").write_text("""#include <cstring>
int length(const char* s) { return static_cast<int>(std::strlen(s)); }
int main() { return length("hello") - 5; }
""")
    p = build("cxx_ok", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    assert subprocess.run([root / "cxx_ok/product"]).returncode == 0
    report = json.loads(command(pork, "--shield=cxx_ok", "--trust=trust_cxx.txt", "--shield-json"))
    assert report["level"] == "stone" and report["std"]["library"] == "libstdc++", report
    assert report["std"]["versions"][0].startswith("libstdc++ "), report["std"]
    assert report["std"]["functions"] == [{"name": "strlen", "callers": ["length"]}], report["std"]
    (root / "main.cpp").write_text("""#include <string>
int length(const std::string& s) { return static_cast<int>(s.size()); }
int main() { return length("hello") - 5; }
""")
    p = build("cxx_instances", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode != 0 and "unsupported inline definitions" in p.stderr, p.stderr

    # Unsupported combinations.
    p = build("both", sources=["main.c"], language="c11", stdlib="glibc", runtime=True)
    assert p.returncode != 0 and "exclude each other" in p.stderr, p.stderr
    p = build("cxx", sources=["main.c"], language="c11", stdlib="libstdc++")
    assert p.returncode != 0 and "needs a C++ product" in p.stderr, p.stderr
