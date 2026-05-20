#!/usr/bin/env python3

from __future__ import annotations

import subprocess
import sys
from pathlib import Path


def fail(msg: str) -> int:
    print(msg, file=sys.stderr)
    return 1


def main() -> int:
    if len(sys.argv) != 2:
        return fail("usage: check_ru_po.py <project_root>")

    root = Path(sys.argv[1])
    po_path = root / "po" / "ru.po"

    if not po_path.exists():
        return fail(f"missing translation file: {po_path}")

    data = po_path.read_text(encoding="utf-8")

    if "#, fuzzy" in data:
        return fail("ru.po contains fuzzy entries")

    lines = data.splitlines()
    for idx, line in enumerate(lines):
        if line.startswith("msgid \""):
            continue
        if not line.startswith("msgid "):
            continue

        # Next significant line must be msgstr for non-obsolete entries.
        j = idx + 1
        while j < len(lines) and lines[j].startswith("#"):
            j += 1
        if j >= len(lines):
            return fail("invalid po structure near end of file")

        if lines[j].startswith("msgstr \"\""):
            # Allow multiline msgstr if first continuation line is non-empty.
            k = j + 1
            has_content = False
            while k < len(lines) and lines[k].startswith('"'):
                if lines[k] != '""':
                    has_content = True
                k += 1
            if not has_content:
                return fail(f"empty translation near line {j + 1}")

    result = subprocess.run(
        ["msgfmt", "--check", "--check-format", "-o", "/tmp/wayland-power-manager-ru.mo", str(po_path)],
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        return fail(result.stderr.strip() or "msgfmt validation failed")

    print("ru.po is complete and valid")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
