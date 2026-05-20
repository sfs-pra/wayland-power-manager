#!/usr/bin/env python3

from __future__ import annotations

import sys
from pathlib import Path


def fail(msg: str) -> int:
    print(msg, file=sys.stderr)
    return 1


def main() -> int:
    if len(sys.argv) != 2:
        return fail("usage: check_debug_diagnostics.py <project_root>")

    root = Path(sys.argv[1])
    src = root / "src" / "main.c"
    if not src.exists():
        return fail(f"missing source file: {src}")

    text = src.read_text(encoding="utf-8")

    required_snippets = [
        'if (w->debug_mode) {',
        'gtk_notebook_append_page (GTK_NOTEBOOK (notebook), diagnostics_page, gtk_label_new (_("Diagnostics")));',
        'if (w->debug_mode && diagnostics_page != NULL)',
        'diag_sim_low_btn = make_button_with_icon ("Simulate low", "dialog-warning");',
        'diag_sim_critical_btn = make_button_with_icon ("Simulate critical", "dialog-error");',
    ]

    for snippet in required_snippets:
        if snippet not in text:
            return fail(f"missing diagnostics debug-gating snippet: {snippet}")

    print("debug-only diagnostics wiring is present")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
