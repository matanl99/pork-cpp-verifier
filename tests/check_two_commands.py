"""STN-94: samma fil med två kompileringskommandon (olika -D) och två olika
definitioner av en funktion ger ingen dom för den (CF7, granskning av
ClangFactsSource 2026-12-04). Användning: check_two_commands.py <pork> <katalog>"""
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile


def main() -> int:
    pork, data = sys.argv[1], pathlib.Path(sys.argv[2])
    with tempfile.TemporaryDirectory() as tmp:
        work = pathlib.Path(tmp)
        shutil.copy(data / "two.cpp", work / "two.cpp")
        db = work / "db"
        db.mkdir()
        file = str(work / "two.cpp")
        commands = [{"directory": str(work), "command": f"clang++ -std=c++23 {extra}-c two.cpp", "file": file}
                    for extra in ("", "-DBAD ")]
        (db / "compile_commands.json").write_text(json.dumps(commands))
        out = subprocess.run([pork, "--no-std-trust", "-p", str(db), file], capture_output=True, text=True)
    text = out.stdout + out.stderr
    want = "f: not-stone: defined differently by two compile commands for the same file"
    if want not in text:
        print(f"FAIL: expected '{want}'\n{text}")
        return 1
    print("PASS two_commands")
    return 0


if __name__ == "__main__":
    sys.exit(main())
