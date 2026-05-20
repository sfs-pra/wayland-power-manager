# wayland-power-manager (starter scaffold)

GTK3 utility for configuring an idle policy around `swayidle` for `labwc`/wlroots sessions.

Current scaffold includes:

- General settings:
  - lock command (default: `swaylock -f`)
  - profile selection for generated `swayidle` config (Auto/AC/Battery)
  - automatic power source detection via UPower, fallback to logind
- System tab:
  - Sleep mode action
  - Inactivity timeout slider
  - "Lock screen when going to sleep" checkbox
  - Lid close action
  - Critical battery block (threshold % and critical action)
- Idle profiles:
  - AC timeout + action
  - Battery timeout + action
- Actions: do nothing, lock, suspend, hibernate, power off
- logind button/lid mapping:
  - lid close action
  - power key action
  - suspend key action
  - generate `/etc/systemd/logind.conf.d` drop-in template in user config
  - optional `pkexec` apply helper
- Save/load settings at `~/.config/wayland-power-manager/settings.ini`
- Generate `~/.config/swayidle/config`
- Restart `swayidle.service` in user systemd session
- Auto-create default `~/.config/swayidle/config` when missing
- Auto-apply on setting changes (debounced): save, regenerate configs, restart swayidle
- Separate `wayland-powerd` user daemon monitors critical battery level from `settings.ini` even when GUI is closed
- Screen off/on commands in swayidle use fallback chain: `swaymsg` -> `wlopm` -> `notify-send` (warning)
- Bottom-right buttons are manual `Cancel`/`Apply`.
- `Cancel` closes the app without applying pending GUI changes, `Apply` saves and applies changes.
- Bottom-left `Состояние` button prints a human-readable summary (including `autodetect (AC/Battery)` for Auto profile).
- `Журнал` and `Копировать` buttons are shown only when GUI is started with `-d`.
- GTK CSS styling tuned for desktop app feel close to classic power manager tools
- Installs a user unit template at `/usr/lib/systemd/user/swayidle.service`

## Screenshot
![Screenshot](screenshot/wayland-power-manager.png)

## Build

```bash
meson setup build
meson compile -C build
```

## Run

```bash
./build/src/wayland-power-manager
```

Debug mode (shows `Журнал`/`Копировать` buttons):

```bash
./build/src/wayland-power-manager -d
```

## Enable user services

After package install:

```bash
systemctl --user daemon-reload
systemctl --user enable --now swayidle.service
systemctl --user enable --now wayland-powerd.service
```

`wayland-power-manager` is used for configuration. `wayland-powerd` is responsible for critical battery actions in the background.

## `wayland-powerd` troubleshooting

- The daemon reads config from `~/.config/wayland-power-manager/settings.ini` for the current user.
- These values are written into the `[system]` INI section when you click `Apply` in GUI:

```ini
[system]
critical_level_percent=10
critical_action=notify
```

- If these lines are missing or invalid, `wayland-powerd` auto-writes safe defaults (`10` and `notify`) to `settings.ini`.
- `wayland-powerd` does not exit when no battery is present: in this case (and when `batticonplus` is detected) daemon keeps AC/Battery profile switching active but disables its own battery alerts.
- Battery tab now has both `Low battery` and `Critical battery` thresholds; both support `Run command` action.
- General tab now includes `Commands` section with `Lock`, `Low battery`, and `Critical battery` command fields.
- Package installs xdg autostart entry (`/etc/xdg/autostart/wayland-power-manager-batticonplus.desktop`) and launcher script (`wayland-batticonplus-launcher`) for `batticonplus`.
- Launcher reads thresholds/actions from `settings.ini` and configures batticonplus left-click to open `wayland-power-manager`.
- Package also installs user preset policy file `/usr/lib/systemd/user-preset/90-wayland-power-manager.preset` and applies `systemctl --global preset` on install/upgrade for `wayland-powerd.service` and `swayidle.service`.
- If your local policy differs, status can still show `disabled`; this is expected when admin/user overrides preset behavior.
- For persistent autostart after login:

```bash
systemctl --user enable --now wayland-powerd.service
```

- Verify with:

```bash
systemctl --user status wayland-powerd.service
journalctl --user -u wayland-powerd.service -f
```

### How critical-battery notification works

- Monitoring is performed by `wayland-powerd` (about every 20 seconds), not by `swayidle`.
- Trigger condition: battery is discharging and charge is `<= critical_level_percent`.
- Anti-spam hysteresis is used: a new trigger is allowed only after charge rises above threshold by about 2%.
- With `critical_action=notify`, daemon runs `notify-send` with critical charge message and current percentage.
- With `critical_action=suspend`/`poweroff`, daemon runs `systemctl suspend` or `systemctl poweroff`.
- If `notify-send` is missing, `notify` action will not show a popup; install `libnotify`.
- The critical-battery comment in `~/.config/swayidle/config` is informational only; actual logic is in `wayland-powerd`.

## Quick scenarios

- **Laptop daily use (recommended):** keep profile on `Auto`, set battery sleep timeout to 10-15 min, AC timeout to 20-30 min, enable lock-on-sleep, then click `Apply`.
- **Docked workstation:** set profile to `AC`, keep battery alerts configured anyway, and let `wayland-powerd` keep runtime policy switching ready when undocked.
- **With batticonplus tray:** install/start `batticonplus`; `wayland-powerd` keeps AC/Battery policy switching active but disables duplicate battery alerts to avoid double notifications.

## Packaging

- `PKGBUILD` - `-git` variant (set real `url`/`source` first).
- `PKGBUILD.local` - local build from current directory, no remote git.
- `.SRCINFO` and `.SRCINFO.local` are generated for these two variants.
- Local build command:

```bash
makepkg -f -p PKGBUILD.local
```

## Notes

- This is an MVP scaffold intended to grow into an `xfce4-power-manager`-like GUI.
- It currently generates a single `swayidle` profile at a time (resolved from Auto/AC/Battery).
- `PKGBUILD` is provided as a `-git` template. Update `url` and `source` to your real repository path.
