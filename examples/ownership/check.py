"""Check the default Stone verdicts and the proposed ownership trace examples."""
from pathlib import Path
import re
import subprocess
import sys
import unittest


def check_path(events):
    """One explicit path, one owner slot. Each successful new starts a lifetime."""
    owner = None
    loan = None
    for step, event in enumerate(events.split()):
        if event == "new":
            if owner is not None:
                return "overwrite"
            owner = step
        elif event == "borrow":
            if owner is None:
                return "no owner"
            loan = owner
        elif event == "read":
            if loan is None or loan != owner:
                return "expired loan"
        elif event == "delete":
            if owner is None:
                return "no owner"
            owner = None
        elif event in ("return", "throw"):
            return "ok" if owner is None else "leak"
        else:
            raise ValueError(event)
    raise ValueError("missing exit")


class Ownership(unittest.TestCase):
    def test_paths(self):
        for events, expected in [
            ("new borrow read delete return", "ok"),
            ("new delete return", "ok"),
            ("new return", "leak"),
            ("new delete new delete return", "ok"),
            ("new new delete return", "overwrite"),
            ("new borrow delete new read delete return", "expired loan"),
            ("new delete delete return", "no owner"),
            ("throw", "ok"),  # construction failed before acquiring an owner
            ("new throw", "leak"),
            ("new delete throw", "ok"),
        ]:
            with self.subTest(path=events):
                self.assertEqual(check_path(events), expected)

    def test_default_stone(self):
        source = Path(__file__).with_name("local.cpp")
        output = subprocess.check_output(
            [pork, "--color=never", "--jobs=1", str(source), "--", "-std=c++23"],
            text=True, timeout=30)
        rows = dict(re.findall(r"local\.cpp:\d+:\d+: (\w+): (.*)", output))
        self.assertEqual(set(rows), {
            "balanced", "branches", "missing_path", "iterations", "skipped_cleanup",
            "exceptional_exit", "cleaned_exit", "ordinary_loan"})
        self.assertEqual(rows.pop("ordinary_loan"), "stone")
        for name, verdict in rows.items():
            with self.subTest(function=name):
                self.assertRegex(verdict, r"^not-stone: new-expression .*STN-106")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: python3 check.py PATH_TO_PORK")
    pork = sys.argv.pop()
    unittest.main()
