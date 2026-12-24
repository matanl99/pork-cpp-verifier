"""Compare the completed-prefix invariant with actual array unwinding."""
from pathlib import Path
import subprocess
import sys
import tempfile

source = r"""
#include <cstdio>
static int next_index, fail_at;
struct Trace {
  int index = next_index++;
  Trace() {
    if (index == fail_at) throw index;
  }
  ~Trace() noexcept { std::printf(" %d", index); }
};
int main() {
  for (int n = 0; n <= 6; ++n) {
    for (fail_at = 0; fail_at <= n; ++fail_at) {
      next_index = 0;
      try {
        Trace* p = new Trace[n];
        delete[] p;
        if (fail_at != n) return 1;
      } catch (int k) {
        if (k != fail_at || k >= n) return 2;
      }
      std::puts("");
    }
  }
}
"""
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / "trace.cpp"
    binary = Path(work) / "trace"
    src.write_text(source)
    subprocess.run([sys.argv[1], "-std=c++23", str(src), "-o", str(binary)], check=True, timeout=30)
    actual = subprocess.check_output([str(binary)], text=True, timeout=5).splitlines()
    expected = ["".join(f" {i}" for i in reversed(range(k))) for n in range(7) for k in range(n + 1)]
    if actual != expected:
        sys.exit(f"destruction order mismatch: {actual} vs {expected}")
