"""PORK_PRE(c) converts c to bool implicitly, when pork runs (the analysis
branch of annotations.hpp) and in an ordinary build with clang and gcc (the
other branch): a class with only an explicit operator bool is an error in
all three, and static_cast<bool> of it, or an int, is accepted by all. In
the ordinary build the compiler's message says what to write."""
import shutil
import subprocess
import sys
from pathlib import Path


MESSAGE = "PORK_PRE: the condition must convert to bool implicitly"


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    include = Path(__file__).resolve().parent.parent / "include"
    flags = ["-std=c++23", f"-I{include}"]
    errors = []
    for name, ok in (("explicit.cpp", False), ("cast.cpp", True)):
        source = str(data / name)
        runs = [("pork", [pork, "--color=never", source, "--", *flags])]
        for compiler in ("clang++", "g++"):
            if shutil.which(compiler):
                runs.append((compiler, [compiler, *flags, "-fsyntax-only", source]))
            else:
                print(f"pre_bool: {compiler} not found, not checked")
        for who, cmd in runs:
            p = subprocess.run(cmd, capture_output=True, text=True)
            if (p.returncode == 0) != ok:
                errors.append(f"{who} {name}: exit {p.returncode}, expected {'0' if ok else 'an error'}")
            elif not ok and who != "pork" and MESSAGE not in p.stderr:
                errors.append(f"{who} {name}: the error does not say '{MESSAGE}'")
    for e in errors:
        print("FAIL " + e)
    print("pre_bool: " + ("FAIL" if errors else "PASS"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
