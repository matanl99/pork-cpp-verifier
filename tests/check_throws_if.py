"""SLV-244 and STN-256. A guard has no runtime effect. A project marker
with the same annotation remains an ordinary call."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / "include"
flags = ["-std=c++23", f"-I{include}"]

with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / "exits.cpp"
    # Evaluating the guard would make the constant expression invalid.
    source.write_text("""#include <pork/annotations.hpp>
#include <stdexcept>
bool side_effect();
constexpr int value(int n) {
  PORK_THROWS_IF(std::runtime_error, side_effect() || 1 / n > 0);
  return n;
}
static_assert(value(0) == 0);
""")
    for compiler in ("clang++", "g++"):
        if shutil.which(compiler):
            subprocess.run([compiler, *flags, "-fsyntax-only", source], check=True)

    source.write_text("""#include <pork/annotations.hpp>
#include <stdexcept>
int counter = 0;
template <class E> [[clang::annotate("pork::throws_if")]]
void fake(bool condition) { if (condition) ++counter; }
int caller(int n) {
  fake<std::runtime_error>(n < 0);
  return n;
}
void real(bool bad) {
  PORK_THROWS_IF(std::runtime_error, bad);
  if (bad) throw std::runtime_error("error");
}
""")
    result = subprocess.run([binary, "--no-config", "--color=never", "--assumptions=full",
                             source, "--", *flags], capture_output=True, text=True)
    assert result.returncode == 0, result
    assert "caller: not-stone" in result.stdout, result
    assert "real: stone: assuming throws std::runtime_error" in result.stdout, result
