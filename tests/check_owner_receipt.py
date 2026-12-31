"""Build, link and execute a client, then check its static library receipt."""
import re
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
compiler, archiver = sys.argv[2:]
trust = Path(__file__).resolve().parents[1] / "examples/ownership/scalar.trust"


def run(*args, expected=0):
    result = subprocess.run(args, cwd=work, text=True, capture_output=True, timeout=30)
    if result.returncode != expected:
        sys.exit(f"{args} returned {result.returncode}\n{result.stdout}{result.stderr}")
    return result.stdout + result.stderr


def analyse(source, *flags, expected=0):
    return run(pork, "--jobs=1", "--color=never", "--hints=no", *flags,
               source, "--", "-std=c++23", expected=expected)


def require(output, pattern):
    if not re.search(pattern, output):
        sys.exit(f"missing {pattern!r}\n{output}")


with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    header = root / "value.hpp"
    library = root / "libvalue.a"
    receipt = root / "value.receipt"
    public = "int read_value(const int* p);\nconst int* borrow(const int* p);\n"
    header.write_text(public)
    (root / "value.cpp").write_text("""
#include "value.hpp"
int read_value(const int* p) { return *p; }
const int* borrow(const int* p) { return p; }
""")
    (root / "client.cpp").write_text("""
#include "value.hpp"
int owned(int n) {
  int* p = new int(n);
  int x = *p;
  delete p;
  return x;
}
int linked(int n) { return read_value(&n); }
void wrong_release(int n) {
  const int* p = borrow(&n);
  delete p;
}
int invalid() { return read_value(nullptr); }
int combined(int n) { return linked(owned(n)); }
int main() { return combined(42) == 42 ? 0 : 1; }
""")
    run(compiler, "-std=c++23", "-c", "value.cpp", "-o", "value.o")
    run(archiver, "rcs", library, "value.o")
    run(compiler, "-std=c++23", "client.cpp", library, "-o", "client")
    run(root / "client")
    export = [f"--receipt-out={receipt}", f"--receipt-library={library}", f"--receipt-header={header}"]
    require(analyse("value.cpp", *export), r"read_value: stone")
    use = f"--receipt={receipt}"
    flags = ["--local-owners", "--trust", str(trust)]
    require(analyse("client.cpp", *flags), r"linked: not-stone: .*read_value")
    default = analyse("client.cpp", use)
    require(default, r"linked: stone: .*receipt libvalue\.a")
    require(default, r"owned: not-stone: calls .operator (new|delete).")
    output = analyse("client.cpp", use, *flags)
    require(output, r"combined: stone: .*receipt libvalue\.a")
    require(output, r"invalid: not-stone: .*null")
    require(output, r"wrong_release: not-stone: delete-expression")
    header.write_text(public + "\n")
    require(analyse("client.cpp", use, *flags, expected=2), r"header .* has changed")
    header.write_text(public)
    (root / "value.cpp").write_text("int read_value(const int* p) { return *p + 1; }\n")
    run(compiler, "-std=c++23", "-c", "value.cpp", "-o", "value.o")
    run(archiver, "rs", library, "value.o")
    require(analyse("client.cpp", use, *flags, expected=2), r"is not the library .*SHA-256 differs")

# A receipt does not record what local ownership requires of the callers
# (STN-244, STN-228): an exported function that uses it is not-stone there,
# with the reason; the analysis itself still calls it stone.
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    (root / "owned.hpp").write_text("int owned(int n);\nint plain(int n);\n")
    (root / "owned.cpp").write_text("""
#include "owned.hpp"
int owned(int n) {
  int* p = new int(n);
  int x = *p;
  delete p;
  return x;
}
int plain(int n) { return n + 0; }
""")
    run(compiler, "-std=c++23", "-c", "owned.cpp", "-o", "owned.o")
    run(archiver, "rcs", "libowned.a", "owned.o")
    for flags in ([], ["--local-owners"]):
        exported = analyse("owned.cpp", "--trust", str(trust), *flags, "--receipt-out=owned.receipt",
                           "--receipt-library=libowned.a", "--receipt-header=owned.hpp")
        require(exported, r"owned: stone")
        text = (root / "owned.receipt").read_text()
        require(text, r"  name owned\n(  .*\n)*?  level not-stone\n"
                      r"  reason local ownership \(STN-244\) is not recorded in a receipt\n")
        require(text, r"  name plain\n(  .*\n)*?  level stone\n")

# Check the same concrete template in a joint analysis and through a receipt.
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    fixtures = Path(__file__).resolve().parent / "unique_owner"
    for name in ("point.hpp", "lib.cpp", "client.cpp"):
        (root / name).write_bytes((fixtures / "point" / name).read_bytes())
    run(compiler, "-std=c++23", "-c", "lib.cpp", "-o", "lib.o")
    run(archiver, "rcs", "libpoint.a", "lib.o")
    run(compiler, "-std=c++23", "client.cpp", "libpoint.a", "-o", "client")
    run(root / "client")
    flags = ["--trust", fixtures / "unique_owner.trust"]
    joint = analyse("client.cpp", *flags, "lib.cpp")
    exported = analyse("lib.cpp", *flags, "--receipt-out=point.receipt",
                       "--receipt-library=libpoint.a", "--receipt-header=point.hpp")
    require(exported, r"by_ref: stone: requires non-empty 'a.p'")
    imported = analyse("client.cpp", *flags, "--receipt=point.receipt")
    for name in ("good", "returned", "direct", "local_move", "main"):
        require(joint, rf": {name}: stone")
        require(imported, rf": {name}: stone: assuming receipt libpoint\.a")
    for name in ("empty", "empty_direct", "returned_empty", "after"):
        for output in (joint, imported):
            require(output, rf": {name}: not-stone: loans: .*may be empty")

# A library using the extended array proof can publish its Stone verdict.
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    (root / "array.hpp").write_text("int array_value();\n")
    (root / "array.cpp").write_text("""
#include "array.hpp"
#include <cstddef>
class Array {
  int* p;
  std::size_t len;
public:
  Array() : p(nullptr), len(0) {}
  Array(const Array&) = delete;
  Array& operator=(const Array&) = delete;
  ~Array() { delete[] p; }
  void resize(std::size_t n) {
    int* next = new int[n]{};
    delete[] p;
    p = next;
    len = n;
  }
  int read(std::size_t i) const { return p[i]; }
};
int array_value() { Array a; a.resize(1); return a.read(0); }
""")
    (root / "client.cpp").write_text('#include "array.hpp"\nint main() { return array_value(); }\n')
    run(compiler, "-std=c++23", "-c", "array.cpp", "-o", "array.o")
    run(archiver, "rcs", "libarray.a", "array.o")
    run(compiler, "-std=c++23", "client.cpp", "libarray.a", "-o", "client")
    run(root / "client")
    exported = analyse("array.cpp", "--trust", trust, "--receipt-out=array.receipt",
                       "--receipt-library=libarray.a", "--receipt-header=array.hpp")
    require(exported, r"array_value: stone")
    # operator new[]/delete[] come from the library's trust file: the client
    # trusts them too, or the receipt is no reason to (STN-228).
    require(analyse("client.cpp", "--trust", trust, "--receipt=array.receipt"),
            r"main: stone: assuming receipt libarray\.a")
    require(analyse("client.cpp", "--receipt=array.receipt"),
            r"main: not-stone: calls 'array_value', whose receipt from libarray\.a assumes 'operator (new|delete)\[\]', "
            r"which is not trusted here")
