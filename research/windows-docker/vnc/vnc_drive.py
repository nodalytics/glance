#!/usr/bin/env python3
"""Drive the glance Windows VM headlessly over VNC.

dockur/windows runs QEMU, which serves a raw VNC display on :5900 INSIDE the
container. From the lab host that is reachable at the container's bridge IP, so
this helper -- capture the screen, move/click the mouse, press keys, type text --
is a full observe-and-drive channel with NO guest SSH or RDP. It is the dev-side
tool used to install and drive the ACR Poker client for glance calibration
(issue #23 / the north star); glance's own Win32 backend is the eventual driver.

Two VNC quirks this helper handles (both learned the hard way):

  1. The VM's VNC server honors number-row shift (shift-2 -> '@') but NOT
     shift+letter (shift-p lands lowercase 'p'). So UPPERCASE letters must be
     sent as the uppercase keysym itself ('P'), while shifted SYMBOLS still need
     the explicit shift-<base> form. keyfor() below does exactly that.
  2. Typed text goes through key events, so secrets would land in argv/process
     lists. `type` and `fill` therefore read the text from STDIN instead.

(A third, separate quirk lives in the .ps1 scripts, not here: `vncdo type` of a
URL/path breaks on ':' and '%', so run share scripts headlessly with
`powershell -ep bypass -file //host.lan/data/<path>.ps1` -- forward slashes, no
shifted chars -- and keep every guest .ps1 ASCII-only, since Windows PowerShell
misparses a UTF-8 script without a BOM.)

Usage (from the lab host):
  CIP=$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' glance-winvm)
  VNC=$CIP::5900 python3 vnc_drive.py capture out.png
  VNC=$CIP::5900 python3 vnc_drive.py click 1023 478
  VNC=$CIP::5900 python3 vnc_drive.py key enter
  echo 'Hello, World!' | VNC=$CIP::5900 python3 vnc_drive.py type
  printf '%s\n' 'me@example.com' | VNC=$CIP::5900 python3 vnc_drive.py fill 1023 370

Requires vncdotool (pip install vncdotool); the lab keeps it in ~/vncenv.
"""
import os
import sys
import time

from vncdotool import api

# Shifted symbols the VNC server DOES shift correctly (number row + friends).
SHIFT_SYM = {
    '@': 'shift-2', '!': 'shift-1', '#': 'shift-3', '$': 'shift-4', '%': 'shift-5',
    '^': 'shift-6', '&': 'shift-7', '*': 'shift-8', '(': 'shift-9', ')': 'shift-0',
    '_': 'shift-minus', '+': 'shift-equal', '?': 'shift-slash', ':': 'shift-semicolon',
    '"': 'shift-apostrophe', '<': 'shift-comma', '>': 'shift-period',
    '{': 'shift-bracketleft', '}': 'shift-bracketright', '|': 'shift-backslash',
    '~': 'shift-grave',
}


def keyfor(ch):
    """vncdotool key name for a single character (see the shift quirk above)."""
    if ch.isupper():
        return ch                    # uppercase keysym directly, NOT shift-<x>
    return SHIFT_SYM.get(ch, ch)     # lowercase / digits / . - / ; = pass through


def type_text(client, s, delay=0.04):
    for ch in s:
        client.keyPress(keyfor(ch))
        time.sleep(delay)


def main():
    server = os.environ.get('VNC')
    if not server:
        sys.exit('set VNC=<container-ip>::5900')
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'capture'
    client = api.connect(server)
    client.timeout = 30
    try:
        if cmd == 'capture':
            out = sys.argv[2] if len(sys.argv) > 2 else '/tmp/vmscreen.png'
            client.captureScreen(out)
            print('captured', out)
        elif cmd == 'click':
            x, y = int(sys.argv[2]), int(sys.argv[3])
            client.mouseMove(x, y)
            client.mousePress(1)
        elif cmd == 'key':
            client.keyPress(sys.argv[2])
        elif cmd == 'type':                    # text from stdin (keeps it off argv)
            type_text(client, sys.stdin.readline().rstrip('\n'))
        elif cmd == 'fill':                    # click a field, clear it, type stdin
            x, y = int(sys.argv[2]), int(sys.argv[3])
            client.mouseMove(x, y)
            client.mousePress(1)
            time.sleep(0.3)
            client.keyPress('ctrl-a')
            client.keyPress('delete')
            time.sleep(0.2)
            type_text(client, sys.stdin.readline().rstrip('\n'))
        else:
            sys.exit('unknown command: ' + cmd)
    finally:
        client.disconnect()
        try:
            api.shutdown()
        except Exception:
            pass


if __name__ == '__main__':
    main()
