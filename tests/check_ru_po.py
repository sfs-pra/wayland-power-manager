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
    idx = 0
    while idx < len(lines):
        line = lines[idx]
        if line.startswith("#") or not line.startswith("msgid "):
            idx += 1
            continue

        msgid_segments = [line[len("msgid ") :]]
        idx += 1
        while idx < len(lines) and lines[idx].startswith('"'):
            msgid_segments.append(lines[idx])
            idx += 1

        while idx < len(lines) and lines[idx].startswith("#"):
            idx += 1
        if idx >= len(lines):
            return fail("invalid po structure near end of file")
        if not lines[idx].startswith("msgstr "):
            return fail(f"invalid po structure near line {idx + 1}")

        msgstr_line = idx + 1
        msgstr_segments = [lines[idx][len("msgstr ") :]]
        idx += 1
        while idx < len(lines) and lines[idx].startswith('"'):
            msgstr_segments.append(lines[idx])
            idx += 1

        if all(segment == '""' for segment in msgid_segments):
            continue
        if all(segment == '""' for segment in msgstr_segments):
            return fail(f"empty translation near line {msgstr_line}")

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
