# Headless VNC channel into the glance Windows VM

dockur/windows runs the guest under QEMU, which serves a **raw VNC display on
`:5900` inside the container**. From the lab host that port is reachable at the
container's bridge IP, so we can **capture the screen and inject mouse/keyboard
with no guest SSH or RDP** — the channel used to install and drive the ACR Poker
client for glance calibration (issue #23 / the north star). glance's own Win32
backend is the eventual driver; this is the dev-side tooling.

## Setup (lab host)

```bash
python3 -m venv ~/vncenv
~/vncenv/bin/pip install vncdotool pillow
CIP=$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' glance-winvm)
```

`~/vncenv/bin/vncdo -s "$CIP::5900" capture /tmp/vmscreen.png` grabs a frame;
`vncdo -s "$CIP::5900" move X Y click 1` / `... key enter` inject input.

## Scripts here

- **`vnc_drive.py`** — general helper: `capture out.png`, `click X Y`,
  `key <name>`, `type` (text from stdin), `fill X Y` (click a field, clear it,
  type stdin). Run as `VNC=$CIP::5900 python3 vnc_drive.py <cmd> ...`.
- **`acr_login.py`** — the ACR auto-login flow: pipe `EMAIL` then `PASSWORD`
  (one per line) on stdin; it fills the form, clicks LOG IN and captures.

```bash
# ACR auto-login (creds from a gitignored file, piped via stdin so they never
# hit a process list):
printf '%s\n%s\n' "$ACR_EMAIL" "$ACR_PASSWORD" | VNC=$CIP::5900 python3 acr_login.py
```

## The three gotchas (so you don't re-learn them)

1. **shift+letter lands lowercase.** The VM's VNC server honors number-row shift
   (`shift-2` → `@`) but not `shift-p` (→ lowercase `p`). Send **uppercase
   letters as the uppercase keysym itself** (`keyPress('P')`); shifted *symbols*
   still use `shift-<base>`. `vnc_drive.keyfor()` encodes this.
2. **`vncdo type` of a URL/path breaks** on `:` and `%`. To run a script off the
   read-only `\\host.lan\Data` share, type a command with **no shifted chars**:
   `powershell -ep bypass -file //host.lan/data/<path>.ps1` (forward slashes).
3. **Windows PowerShell misparses a UTF-8 `.ps1` without a BOM** when it contains
   non-ASCII (e.g. em dashes) — the string terminator breaks. **Keep every guest
   `.ps1` ASCII-only.**

## ACR login state (as of client 2.45.1)

Auto-login is proven: correct credentials are accepted. A **first login from a
new device/IP** triggers an ACR email verification link that must be clicked
before the lobby opens — a one-time, user-side step outside automation. After
the device is verified, re-login reaches the lobby and navigation can continue.
