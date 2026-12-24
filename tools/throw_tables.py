"""Generate the private Clang adapter tables for BRZ-2."""
from pathlib import Path
import re
import sys

TABLES = {
    "class": "kResourceOnlyClasses",
    "function": "kResourceOnlyFunctions",
    "checked-format": "kCheckedFormat",
    "format-argument": "kFormatClasses",
    "size-class": "kSizeClasses",
    "size-member": "kSizeMembers",
}


def generate(source):
    entries = {kind: {} for kind in TABLES}
    for number, line in enumerate(source.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        row = re.fullmatch(r"([a-z-]+)\s+([A-Za-z_]\w*)\s+\[([a-z0-9._-]+)\]", line, re.ASCII)
        if not row:
            raise ValueError(f"line {number}: expected category name [reference]")
        kind, name, _ = row.groups()
        if kind not in TABLES:
            raise ValueError(f"line {number}: unknown category {kind}")
        if name in entries[kind]:
            raise ValueError(f"line {number}: duplicate {kind} {name} (first on line {entries[kind][name]})")
        entries[kind][name] = number

    lines = ["// Generated from summaries/std-throws.txt. Included inside namespace pork."]
    for kind, table in TABLES.items():
        lines.append(f"inline const std::set<std::string_view> {table} = {{")
        lines.extend(f'    "{name}",' for name in entries[kind])
        lines.append("};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    source, output = map(Path, sys.argv[1:])
    try:
        text = generate(source.read_text(encoding="utf-8"))
    except ValueError as error:
        sys.exit(f"{source}: {error}")
    output.write_text(text, encoding="utf-8")
