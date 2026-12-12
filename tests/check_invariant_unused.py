"""SLV-19: the invariant of a class template is instantiated before clang's
end-of-unit check for unused functions, so a helper that only the invariant
calls gives no -Wunused-function warning (as with an explicit instantiation).
The verdicts still include the specialization's invariant."""
import subprocess
import sys
from pathlib import Path


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    include = Path(__file__).resolve().parent.parent / "include"
    proc = subprocess.run([pork, str(data / "unused.cpp"), "--", "-std=c++23", "-Wall", f"-I{include}"],
                          capture_output=True, text=True)
    errors = []
    if "-Wunused" in proc.stderr or "-Wunneeded" in proc.stderr:
        errors.append(f"clang warns about an unused helper:\n{proc.stderr}")
    if "Bounded<10>::pork_invariant: " not in proc.stdout:
        errors.append(f"no verdict for the specialization's invariant:\n{proc.stdout}")
    for e in errors:
        print("FAIL", e)
    print("invariant_unused: ok" if not errors else f"invariant_unused: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
