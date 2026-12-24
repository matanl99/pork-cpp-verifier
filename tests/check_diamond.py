"""Compare the analyzer with ordinary compiled executions over every byte."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
include = f"-I{root / 'include'}"
binary = Path(sys.argv[1]).resolve()
if not shutil.which("cbmc"):
    sys.exit(77)


def check(folder, sources, *flags, mode="--diamond", jobs=1, style="word"):
    report = folder / "report"
    paths = []
    for name, body in sources.items():
        path = folder / name
        path.write_text("#include <pork/annotations.hpp>\n" + body)
        paths.append(path)
    text = subprocess.check_output(
        [binary, mode, f"--silver-cache={folder / 'cache'}", "--silver-eva=false",
         f"--jobs={jobs}", f"--silver-jobs={jobs}", f"--verdict={style}", "--color=never",
         f"--verdicts-out={report}", *flags, *paths, "--", "-std=c++23", include], text=True)
    return {r["name"]: r for r in map(json.loads, report.read_text().splitlines())}, text


with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    cases = [(0, 0, 0), (1, 0, 255), (0, 1, 255), (42, 42, 41), (0, 0, 128), (3, 5, 0)]
    src = ""
    for k, (lo, minimum, flip) in enumerate(cases):
        src += f"""
int spec{k}(unsigned char x) {{
  PORK_PRE(x >= {lo});
  return x == {flip} && {k} != 0 ? 256 : x;
}}
PORK_EQUIVALENT(spec{k}) int test{k}(unsigned char x) {{
  PORK_PRE(x >= {minimum});
  return x;
}}
"""
    rows, text = check(folder, {"byte.cpp": src})
    driver = '#include "byte.cpp"\n#include <cstdio>\nint main() {\n'
    for k, (lo, minimum, _) in enumerate(cases):
        driver += f"""
  bool ok{k} = true;
  for (int x = {lo}; x <= 255; ++x)
    if (x < {minimum} || spec{k}(x) != test{k}(x)) ok{k} = false;
  std::printf("%d\\n", ok{k});
"""
    (folder / "main.cpp").write_text(driver + "}\n")
    subprocess.run(["c++", "-std=c++23", include, "main.cpp", "-o", "native"], check=True, cwd=folder)
    outcomes = subprocess.check_output([folder / "native"], text=True).splitlines()
    for k, outcome in enumerate(outcomes):
        assert rows[f"test{k}"]["level"] == ("diamond" if outcome == "1" else "stone"), text
    print(len(outcomes), "exhaustive byte comparisons agree")

    state = root / "tests/data/diamond/state.cpp"
    rows, text = check(folder, {"state.cpp": state.read_text()})
    for name in ("reset", "Pair::third"):
        assert rows[name]["level"] == "diamond", text
    for name in ("skip", "both", "Pair::second"):
        assert rows[name]["diamond"]["status"] == "different", text
    assert "implementation this.a" in text and "reference this.b" in text, text
    assert "aliasing" in rows["move_to"]["diamond"]["detail"], text

    fp = root / "tests/data/diamond/float.cpp"
    rows, text = check(folder, {"float.cpp": fp.read_text()})
    assert rows["copy"]["level"] == "diamond", text
    assert rows["neg"]["diamond"]["status"] == "different" and "-0 [1" in text, text
    assert rows["negate"]["diamond"]["status"] == "different", text
    assert rows["plus"]["diamond"]["status"] == "unknown", text
