"""--jobs ändrar inte domarna: samma filer i en körning med en tråd och med
flera ska ge byte-identisk utdata och samma exit-kod (STN-46/48: samma kod,
samma dom).

Standard: alla fall med flera TU:er (kataloger i korpusen: anrop, dispatch och
ODR mellan TU:er) och var åttonde fil i övrigt, fler TU:er än trådar, så att
sammanslagningen per TU och delat tillstånd mellan trådarna prövas. Tar
sekunder. `--all`: hela korpusen (minuter, ctest jobs_same_verdicts_all).

Användning: check_jobs.py <pork> <corpus> [--all]"""
import pathlib, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from check_corpus import std_flag  # noqa: E402

args = [a for a in sys.argv[1:] if a != "--all"]
pork, corpus = args[0], pathlib.Path(args[1])
def compiles_as_cxx23(p):
    """All files go to one run with -std=c++23: a file whose `// std:` line asks
    for a later standard (c++26) does not compile there and is left out."""
    m = re.fullmatch(r"-std=c\+\+(\d+)", std_flag([p]))
    return m is None or int(m.group(1)) <= 23
def has_error_case(p):
    """A file with an `// expect-error:` line may hold an error that stops the
    compilation of the whole run, which then has no verdicts for any file."""
    return "// expect-error:" in pathlib.Path(p).read_text(encoding="utf-8", errors="replace")
def classified_alone(p):
    """pork on the file alone produces a classification: its errors do not
    stop the compilation (`396_user_view_errors.cpp`), so it may join the
    shared run. Without one (exit 2, `1040_declared_effect_errors.cpp`) it
    would leave the whole run without verdicts."""
    r = subprocess.run([pork, "--jobs=1", "--no-std-trust", str(p), "--", "-std=c++23",
                        f"-I{corpus.parent / 'include'}"], capture_output=True, text=True)
    return r.returncode != 2 and r.stdout.strip() != ""
def usable(p):
    return compiles_as_cxx23(p) and (not has_error_case(p) or classified_alone(p))

if "--all" in sys.argv:
    files = sorted(str(p) for p in corpus.rglob("*.cpp") if usable(p))
    least = 500
else:
    multi = sorted(str(p) for d in sorted(corpus.iterdir()) if d.is_dir() for p in d.rglob("*.cpp"))
    files = [f for f in multi + sorted(str(p) for p in corpus.glob("*.cpp"))[::8] if usable(pathlib.Path(f))]
    least = 300
def run(jobs):
    args = ["--", "-std=c++23", f"-I{corpus.parent / 'include'}"]
    r = subprocess.run([pork, f"--jobs={jobs}", "--no-std-trust", *files, *args], capture_output=True, text=True)
    return r.returncode, r.stdout
# De tre körningarna samtidigt: testet jämför utdata, inte tider.
with ThreadPoolExecutor(3) as pool:
    one, *others = pool.map(run, (1, 2, 8))
if one[1].count("\n") < least:
    sys.exit(f"too few verdicts with --jobs=1 ({one[1].count(chr(10))}), the test checks nothing")
for jobs, other in zip((2, 8), others):
    if other != one:
        sys.exit(f"--jobs={jobs} differs from --jobs=1 (exit {other[0]} vs {one[0]})")
print(f"{len(files)} files, {one[1].count(chr(10))} verdicts, identical with --jobs=1/2/8")
