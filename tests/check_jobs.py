"""--jobs ändrar inte domarna: samma filer i en körning med en tråd och med
flera ska ge byte-identisk utdata och samma exit-kod (STN-46/48: samma kod,
samma dom).

Standard: alla fall med flera TU:er (kataloger i korpusen: anrop, dispatch och
ODR mellan TU:er) och var åttonde fil i övrigt, fler TU:er än trådar, så att
sammanslagningen per TU och delat tillstånd mellan trådarna prövas. Tar
sekunder. `--all`: hela korpusen (minuter, ctest jobs_same_verdicts_all).

Användning: check_jobs.py <pork> <corpus> [--all]"""
import pathlib, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

args = [a for a in sys.argv[1:] if a != "--all"]
pork, corpus = args[0], pathlib.Path(args[1])
if "--all" in sys.argv:
    files = sorted(str(p) for p in corpus.rglob("*.cpp"))
    least = 500
else:
    multi = sorted(str(p) for d in sorted(corpus.iterdir()) if d.is_dir() for p in d.rglob("*.cpp"))
    files = multi + sorted(str(p) for p in corpus.glob("*.cpp"))[::8]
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
