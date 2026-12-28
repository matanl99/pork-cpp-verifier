"""Compare tool status and diagnostics with and without PORK_BRIEF."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


TESTS = Path(__file__).resolve().parent


def run(cmd, brief):
    return subprocess.run(cmd, capture_output=True, text=True,
                          env={**os.environ, "PORK_BRIEF": str(int(brief))})


def main(pork):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        plain = root / "plain.cpp"
        plain.write_text("// expect: stone\nint one() { return 1; }\n")
        check = [sys.executable, "-I", TESTS / "check_corpus.py", pork, root]
        good = run(check, True)
        assert good.returncode == 0 and "1 passed" in good.stdout and "PASS" not in good.stdout, good
        (root / "wrong.cpp").write_text("// expect: not-stone\nint two() { return 2; }\n")
        full, brief = run(check, False), run(check, True)
        assert full.returncode == brief.returncode == 1, (full, brief)
        assert "PASS plain.cpp" in full.stdout and "PASS" not in brief.stdout
        assert "FAIL wrong.cpp" in brief.stdout and "1 failed" in brief.stdout
        assert full.stdout.split("FAIL", 1)[1] in brief.stdout
        oracle = [sys.executable, "-I", TESTS / "check_runtime.py", pork, root]
        assert run(oracle + ["--list"], True).stdout == run(oracle + ["--list"], False).stdout
        assert "0 errors in" in run(oracle, True).stdout
        ctest = root / "CTestTestfile.cmake"
        cmd = ["bash", "-c", 'source "$1" && run_ctest --test-dir "$2"', "test", TESTS / "ctest_output.sh", tmp]
        ctest.write_text('add_test(good "true")\n')
        passed = run(cmd, True)
        assert passed.returncode == 0 and len(passed.stdout.splitlines()) == 1, passed
        assert passed.stdout.endswith("s\n"), passed
        ctest.write_text('add_test(bad "sh" "-c" "echo expected-result && exit 1")\n')
        failed = run(cmd, True)
        assert failed.returncode == run(cmd, False).returncode != 0, failed
        assert "expected-result" in failed.stdout and "1 failed" in failed.stdout, failed
        for first, second, failures in [("true", "true", 0), ("true", "false", 1),
                                        ("false", "true", 1), ("false", "false", 2)]:
            ctest.write_text(f'add_test(first "{first}")\nadd_test(second_esbmc "{second}")\n')
            cmd = ["bash", TESTS / "full_round.sh", tmp]
            full, brief = run(cmd, False), run(cmd, True)
            assert full.returncode == brief.returncode == int(failures > 0), (full, brief)
            assert brief.stdout.count("CTest:") == 1 and "% tests passed" not in brief.stdout, brief
            assert f"{2-failures} passed, {failures} failed out of 2 in " in brief.stdout, brief
            assert brief.stdout.endswith("s\n"), brief
            if failures:
                assert "Failed" in brief.stdout, brief
    print("Brief corpus, runtime and CTest checks passed")


if __name__ == "__main__":
    main(sys.argv[1])
