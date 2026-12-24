"""Build, link and execute a client, then check its static library receipt."""
import re
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
compiler, archiver = sys.argv[2:]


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
    (root / "joined.hpp").write_text("int joined();\n")
    (root / "joined.cpp").write_text("""#include "joined.hpp"
#include <thread>
#include <functional>
static void send(int& x) { x = 42; }
int joined() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (t.joinable()) t.join();
  return x;
}
""")
    (root / "client.cpp").write_text('#include "joined.hpp"\nint main() { return joined() == 42 ? 0 : 1; }\n')
    run(compiler, "-std=c++23", "-pthread", "-c", "joined.cpp")
    run(archiver, "rcs", "libjoined.a", "joined.o")
    run(compiler, "-std=c++23", "-pthread", "client.cpp", "libjoined.a", "-o", "client")
    run("./client")
    exported = analyse("joined.cpp", "--receipt-out=joined.receipt",
                       "--receipt-library=libjoined.a", "--receipt-header=joined.hpp")
    require(exported, r"joined: stone")
    require(analyse("client.cpp"), r"main: not-stone")
    # A receipt cannot grant trust in the library's thread operations.
    trust = root / "client.trust"
    trust.write_text("type std::thread\nstd::thread::join\n")
    args = ("client.cpp", "--receipt=joined.receipt", "--trust=client.trust")
    require(analyse(*args), r"main: not-stone: .*'std::thread::joinable'.*STN-228")
    trust.write_text("type std::thread\nstd::thread::join\nstd::thread::joinable\n")
    require(analyse(*args), r"main: stone: assuming receipt libjoined\.a")
