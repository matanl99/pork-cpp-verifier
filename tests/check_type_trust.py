"""STN-4: en trust-post `type X` för en vanlig klass i en systemheader
(std::filesystem::path) gäller; för en klass i projektet, eller ett namn som
inte finns i källorna, har den ingen verkan, och pork varnar för den.
Användning: check_type_trust.py <pork> <katalog>"""
import subprocess
import sys
from pathlib import Path


def main() -> int:
    pork, data = sys.argv[1], Path(sys.argv[2])
    out = subprocess.run([pork, "--assumptions=full", "--no-std-trust", f"--trust={data / 'lib.trust'}", str(data / "lib.cpp"),
                          "--", "-std=c++23"], capture_output=True, text=True)
    text = out.stdout + out.stderr
    want = [
        "empty_path: stone: assuming std::filesystem::path::empty, type std::filesystem::path",
        "read: not-stone:",
        "pork: warning: the trust file entry 'type MyClass' names a class of the project",
        "pork: warning: the trust file entry 'type std::nonexistent' names no class template",
    ]
    missing = [w for w in want if w not in text]
    if missing or "type std::filesystem::path' names" in text:
        print(f"FAIL: missing {missing}\n{text}")
        return 1
    print("PASS type_trust")
    return 0


if __name__ == "__main__":
    sys.exit(main())
