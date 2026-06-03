# AGENTS.md

GTK3/C11 power-manager frontend for Wayland (`labwc`/wlroots) that configures an idle
policy around `swayidle` + `systemd-logind`. Build system is **Meson + Ninja**. No commits
yet on `master` (fresh repo).

## Layout

- `src/main.c` (~2700 LOC) — GUI executable `wayland-power-manager`. Single file, GTK3 + GIO.
- `src/wayland-powerd.c` (~850 LOC) — background daemon `wayland-powerd` (GIO only, no GTK).
- `data/` — desktop files, icons, systemd user units, preset, batticonplus launcher/autostart.
- `po/` — gettext i18n; `ru` is the only locale (`po/LINGUAS`).
- `tests/` — two Python check scripts wired as meson tests.
- `man/` (+ `man/ru/`), `PKGBUILD*` — docs and Arch packaging.

Runtime split: the GUI writes `~/.config/wayland-power-manager/settings.ini` and
`~/.config/swayidle/config`; the daemon reads `settings.ini` **independently**. Critical-battery
logic lives in `wayland-powerd`, NOT in `swayidle` (the swayidle config comment is informational).

## Build / Run / Test

```bash
meson setup build              # add --wipe to reconfigure existing build dir
meson compile -C build
meson test -C build            # runs both checks below; -v for output
./build/src/wayland-power-manager      # add -d for the debug-only Diagnostics tab + Log/Copy buttons
```

`warning_level=2` is set — keep new code warning-clean.

### Tests are gate checks, not unit tests (read before editing `main.c` or `po/ru.po`)

- `tests/check_ru_po.py` (`i18n-ru-complete`): fails if `po/ru.po` has `#, fuzzy` entries, any
  empty `msgstr`, or fails `msgfmt --check`. Requires `gettext` (`msgfmt`) on PATH. Any new
  translatable string must be translated in `ru.po` or this test breaks.
- `tests/check_debug_diagnostics.py` (`diagnostics-debug-gating`): greps `src/main.c` for
  **exact** snippets that keep the Diagnostics tab and "Simulate low/critical" buttons gated
  behind `w->debug_mode`. Editing that area must preserve those literal strings.

## i18n conventions

- Wrap every user-facing string in `_()` (defined as `gettext`). 130+ uses in `main.c`.
- `po/POTFILES.in` lists only `src/main.c` and `src/wayland-powerd.c`.
- `po/meson.build` adds **custom xgettext keywords** so helper args get extracted:
  `make_form_row:2`, `make_labeled_row:2`, `make_button_with_icon:1`, `set_section_header:2`,
  `gtk_combo_box_text_append:3`. New translatable strings should flow through these helpers or
  the keyword list, else they won't be extracted.
- After changing strings, regenerate `po/wayland-power-manager.pot` and update `po/ru.po`.

## Packaging gotchas (Arch)

- Build locally with `makepkg -f -p PKGBUILD.local`. Both `PKGBUILD` and `PKGBUILD.local`
  currently build the **`-local`** package; `PKGBUILD1` is the `-git` variant. (README calls
  `PKGBUILD` the `-git` template — that note is stale.)
- `meson install` does NOT install everything. `PKGBUILD package()` manually installs the
  systemd user units, `user-preset`, batticonplus launcher, autostart `.desktop`, man pages,
  and READMEs. `data/meson.build` only wires `systemd/user`, `applications`, `icons` — so
  `data/autostart/`, `data/systemd/user-preset/`, and `data/batticonplus/` ship via PKGBUILD
  only. When adding packaged files, update the right place(s) accordingly.
- `wayland-power-manager.install` runs `systemctl --global preset` on install/upgrade.

## External dependencies / quirks

- Required: `gtk3`, `glib2`, `systemd`, `swayidle`, `swaylock`. Optional: `upower`
  (preferred AC/battery detection; logind is fallback), `libnotify` (`notify-send`), `wlopm`
  (DPMS without `swaymsg`), `batticonplus`.
- Screen off/on uses a fallback chain: `swaymsg` → `wlopm` → `notify-send` warning.
- When `batticonplus` is detected, the daemon keeps AC/Battery profile switching but suppresses
  its own battery alerts to avoid duplicates.
