"""PORK_POST(T r, cond) whose condition does not use r gives no
-Wunused-parameter from the macro, when pork runs (the analysis branch of
annotations.hpp) and in an ordinary build with clang and gcc (the other
branch). The file's one real unused parameter still gets the warning, so
the warning is on."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

WARNING = re.compile(r"warning: unused parameter ['‘](\w+)['’]")


def unused(stderr):
    return sorted(WARNING.findall(stderr))


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    include = Path(__file__).resolve().parent.parent / "include"
    source = str(data / "post.cpp")
    flags = ["-std=c++23", "-Wall", "-Wextra", f"-I{include}"]
    runs = [("pork", [pork, "--compiler-warnings", source, "--", *flags])]
    for compiler in ("clang++", "g++"):
        if shutil.which(compiler):
            runs.append((compiler, [compiler, *flags, "-fsyntax-only", source]))
        else:
            print(f"post_unused: {compiler} not found, not checked")
    errors = []
    for name, command in runs:
        proc = subprocess.run(command, capture_output=True, text=True)
        if proc.returncode != 0:
            errors.append(f"{name}: exit {proc.returncode}:\n{proc.stderr}")
        elif unused(proc.stderr) != ["y"]:
            errors.append(f"{name}: unused-parameter warnings for {unused(proc.stderr)}, expected only y:\n{proc.stderr}")
    for e in errors:
        print("FAIL", e)
    print("post_unused: ok" if not errors else f"post_unused: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
