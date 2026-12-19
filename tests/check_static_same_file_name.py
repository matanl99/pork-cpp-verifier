"""Two functions with internal linkage and the same name, in files with the
same name in two directories, are two functions (STN-94 does not apply),
in either order of the files: four verdicts, no one-definition-rule
error, and with --silver (when cbmc is there) each is proved against its
own body.

    check_static_same_file_name.py <pork>
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def run(pork, root, files, extra):
    p = subprocess.run([pork, "--color=never", *extra, *files, "--", "-std=c++23"], cwd=root,
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def main():
    pork = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for side, value in (("left", 1), ("right", 0)):
            (root / side).mkdir()
            (root / side / "unit.cpp").write_text(
                f"static int divisor() {{ return {value}; }}\nint {side}() {{ return 12 / divisor(); }}\n")
        for files in (["left/unit.cpp", "right/unit.cpp"], ["right/unit.cpp", "left/unit.cpp"]):
            rc, out = run(pork, root, files, [])
            verdicts = [l for l in out.splitlines() if l.startswith(("left/", "right/")) and
                        (": stone" in l or ": not-stone" in l)]
            if rc != 0 or len(verdicts) != 4 or "one definition rule" in out:
                failures.append(f"{files}: exit {rc}, {len(verdicts)} verdicts:\n{out}")
            if shutil.which("cbmc"):
                rc, out = run(pork, root, files, ["--silver", "--no-silver-cache", "--silver-jobs=1"])
                left = [l for l in out.splitlines() if ": left:" in l]
                right = [l for l in out.splitlines() if ": right:" in l]
                if not (left and left[0].endswith("left: silver") and right and "division by zero" in right[0]):
                    failures.append(f"--silver {files}:\n{out}")
    for f in failures:
        print("FAIL " + f)
    print("static_same_file_name: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
