"""Run the same inputs through both Stone passes. No fallback between passes."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()

# Each condition, step or escape changes one part of the proof.
loops = [
    ("forward", "p=a; p!=a+6; ++p", True),
    ("ordered", "p=a; p<a+6; ++p", True),
    ("swapped", "p=a; a+6>p; ++p", True),
    ("inclusive", "p=a; p<=a+5; ++p", True),
    ("one_past", "p=a; p<=a+6; ++p", False),
    ("stride", "p=a; p<a+6; p+=2", True),
    ("overshoot", "p=a+1; p<a+6; p+=2", False),
    ("skip_end", "p=a; p!=a+5; p+=2", False),
    ("skip_even", "p=a; p!=a+6; p+=2", False),
    ("unknown", "p=a; p<a+6; p+=k", False),
    ("reverse", "p=a+5; p>a; --p", True),
    ("underflow", "p=a+5; p>=a; --p", False),
    ("past_first", "p=a+6; p>a; --p", False),
    ("back_two", "p=a+4; p>a; p-=2", True),
    ("back_skip", "p=a+5; p>a; p-=2", False),
    ("meeting", "p=a,*q=a+5; p<q; ++p,--q", True),
    ("bad_meeting", "p=a,*q=a+6; p<q; ++p,--q", False),
    ("wrong_array", "p=a; p<b+6; ++p", False),
    ("changed", "p=a; p<a+6; ++p", False),
    ("named", "p=a; p<a+n; ++p", True),
]

read = "std::string s(argv[i]);"
args = [
    ("literal", "if(argc<2)return 0; std::string s(argv[1]);", True),
    ("named", "constexpr int n=2; if(argc<n)return 0; std::string s(argv[n-1]);", True),
    ("branch", "if(argc>1){std::string s(argv[1]);}", True),
    ("iterate", "for(int i=1;i<argc;++i){" + read + "}", True),
    ("not_equal", "for(int i=0;i!=argc;++i){" + read + "}", True),
    ("sentinel", "if(argc<2)return 0; std::string s(argv[argc]);", False),
    ("inclusive", "for(int i=1;i<=argc;++i){" + read + "}", False),
    ("overflow", "for(int i=1;i<argc;i+=argc){" + read + "}", False),
    ("changed", "for(int i=1;i<argc;++i){++i;" + read + "}", False),
    ("unguarded", "if(argc>1){} std::string s(argv[1]);", False),
]


def analyze(source, mode):
    cmd = [binary, "--jobs=1", "--color=never", "--no-warnings"]
    if mode:
        cmd.append("--position-intervals")
    result = subprocess.run([*cmd, source, "--", "-std=c++23"], check=True,
                            capture_output=True, text=True, timeout=30)
    return dict(re.findall(r": ([\w:]+): (stone|not-stone)\b", result.stdout))


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "loops.cpp"
    code = ""
    for name, header, _ in loops:
        body = "++p;" if name == "changed" else ""
        code += f"""int {name}(const int (&a)[6], const int (&b)[6], int k) {{
  constexpr int n=6;
  int t=0;
  for (const int* {header}) {{ {body} t += *p; }}
  return t;
}}
"""
    path.write_text(code)
    failures = []
    for mode in (False, True):
        got = analyze(path, mode)
        for name, snippet, _ in args:
            source = Path(tmp) / (name + ".cpp")
            source.write_text("#include <string>\nint main(int argc,char** argv){" + snippet + "return 0;}\n")
            got["argv_" + name] = analyze(source, mode)["main"]
        for prefix, cases in (("", loops), ("argv_", args)):
            accepted = [n for n, _, _ in cases if got[prefix + n] == "stone"]
            print("interval" if mode else "default", prefix or "arrays", len(accepted), accepted)
            for name, _, expected in cases:
                if mode and (name in accepted) != expected:
                    failures.append(prefix + name)
                if not mode and name in accepted and not expected:
                    failures.append("default " + prefix + name)
    assert not failures, failures

    # Compare historical inputs in both modes. Keep the corpus unchanged
    # until the experimental proof has been independently reviewed.
    corpus = Path(__file__).resolve().parents[1] / "corpus"
    for case in (535, 536, 537, 538, 587, 588, 592, 627, 629, 692, 693, 694, 730, 731, 732, 733, 734):
        src = next(corpus.glob(f"{case}_*.cpp"))
        baseline = analyze(src, False)
        compared = analyze(src, True)
        assert baseline and baseline.keys() == compared.keys(), (case, baseline, compared)
        for name, verdict in baseline.items():
            if case == 734 and name == "main":
                assert compared[name] == "stone", compared
            else:
                assert compared[name] == verdict, (case, name, verdict, compared[name])

    # Keep a mutable container under the loan checker for ordered loops.
    path.write_text("""#include <vector>
void halve(std::vector<int>& v) {
  for (int* p=v.data(); p<v.data()+v.size(); ++p) *p /= 2;
}
void grow(std::vector<int>& v) {
  for (int* p=v.data(); p<v.data()+v.size(); ++p) v.push_back(*p);
}
""")
    verdicts = analyze(path, True)
    assert verdicts["halve"] == "stone" and verdicts["grow"] == "not-stone", verdicts

    for snippet, expected in [
        ("for(int i=1;i!=argc;++i){" + read + "}", "not-stone"),
        ("if(argc<1)return 0; for(int i=1;i!=argc;++i){" + read + "}", "stone"),
        ("if(argc<2)return 0; ++argc; std::string s(argv[1]);", "not-stone"),
        ("if(argc<2)return 0; std::string s(argv[1]); auto f=[&argc]{return argc;};", "not-stone"),
    ]:
        path.write_text("#include <string>\nint main(int argc,char** argv){" + snippet + "return 0;}\n")
        assert analyze(path, True)["main"] == expected, snippet

    # Unsigned offsets must never become negative offsets during evaluation.
    path.write_text("""int huge(const int (&a)[6]) {
  int t=0;
  for (const int* p=a+1; p<a+6+18446744073709551615ULL; ++p) t += *p;
  return t;
}
""")
    assert analyze(path, True)["huge"] == "not-stone"
