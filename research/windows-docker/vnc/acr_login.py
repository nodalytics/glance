#!/usr/bin/env python3
"""Auto-login to the ACR Poker client in the VM, over VNC.

Reads the account EMAIL then PASSWORD, one per line, from STDIN (so they never
land in argv / a process list), fills the login form and clicks LOG IN, then
captures the result. The credentials belong in a gitignored file
(e.g. .secrets/acr.env) and are piped in -- never hard-coded or committed.

This is the dev-side proof of the "auto login" flow; glance's Win32 backend +
mapping (anchor on WELCOME!/LOG IN, fields at relative offsets) is the eventual,
resolution-independent driver. Coordinates below are for the MAXIMIZED client at
1280x800 (the dockur VM's default display).

Note the ACR new-device gate: a first login from a new device/IP is accepted but
ACR emails a verification link that must be clicked before the lobby opens. That
step is user-side and outside automation.

Usage (from the lab host):
  CIP=$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' glance-winvm)
  printf '%s\n%s\n' "$ACR_EMAIL" "$ACR_PASSWORD" | VNC=$CIP::5900 python3 acr_login.py
"""
import os
import sys
import time

from vncdotool import api

from vnc_drive import type_text

# Login-form hit points on the maximized 1280x800 ACR client (client 2.45.x).
EMAIL_FIELD = (1023, 370)
PASSWORD_FIELD = (1023, 418)
LOGIN_BUTTON = (1023, 478)


def _fill(client, xy, text):
    client.mouseMove(*xy)
    client.mousePress(1)
    time.sleep(0.4)
    client.keyPress('ctrl-a')
    client.keyPress('delete')
    time.sleep(0.25)
    type_text(client, text)
    time.sleep(0.3)


def main():
    server = os.environ.get('VNC')
    if not server:
        sys.exit('set VNC=<container-ip>::5900')
    email = sys.stdin.readline().rstrip('\n')
    password = sys.stdin.readline().rstrip('\n')
    if not email or not password:
        sys.exit('pipe EMAIL then PASSWORD on stdin, one per line')

    client = api.connect(server)
    client.timeout = 30
    try:
        _fill(client, EMAIL_FIELD, email)
        _fill(client, PASSWORD_FIELD, password)
        client.mouseMove(*LOGIN_BUTTON)
        client.mousePress(1)
        time.sleep(8)                       # auth round-trip
        client.captureScreen('/tmp/vmscreen.png')
        print('submitted login (email=%dch pw=%dch); see /tmp/vmscreen.png'
              % (len(email), len(password)))
    finally:
        client.disconnect()
        try:
            api.shutdown()
        except Exception:
            pass


if __name__ == '__main__':
    main()
