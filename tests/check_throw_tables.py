"""Check the BRZ-2 table generator independently of the C++ compiler."""
from pathlib import Path
import runpy
import unittest

root = Path(__file__).resolve().parents[1]
generate = runpy.run_path(str(root / "tools/throw_tables.py"))["generate"]


class ThrowTables(unittest.TestCase):
    def test_bad_rows(self):
        for row, reason in [
            ("enum sort [algorithms]", "unknown category"),
            ("function sort", "expected category"),
            ('function bad" [algorithms]', "expected category"),
            ("function sort [other]", "duplicate"),
        ]:
            with self.subTest(row=row), self.assertRaisesRegex(ValueError, "line 2: " + reason):
                generate("function sort [algorithms]\n" + row)

    def test_categories(self):
        data = (root / "summaries/std-throws.txt").read_text(encoding="utf-8")
        generated = generate(data)
        for table, name in [("ResourceOnlyClasses", "vector"), ("ResourceOnlyFunctions", "sort"),
                            ("CheckedFormat", "format"), ("FormatClasses", "basic_format_string"),
                            ("SizeClasses", "vector"), ("SizeMembers", "resize")]:
            body = generated.split("k" + table + " = {")[1].split("};")[0]
            self.assertIn(f'"{name}",', body)


if __name__ == "__main__":
    unittest.main()
