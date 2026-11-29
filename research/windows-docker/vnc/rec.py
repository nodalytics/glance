#!/usr/bin/env python3
"""Record the ACR control flow over VNC into numbered PNG frames.

Phases:
  launch [secs]  -- select the ACR desktop icon, press Enter to start it, and
                    record loading -> login screen for ~secs.
  login  [secs]  -- read EMAIL then PASSWORD from stdin, fill the login form,
                    click LOG IN, and record the auth round-trip / device-
                    verification notice for ~secs.

Frames accumulate in /tmp/acrvid as fNNNNN.png (global index continues across
phases) so ffmpeg can stitch them in order. VNC quirk handled: uppercase is sent
as the uppercase keysym; shifted symbols via shift-<base>. Creds come from stdin
so they never land in argv/a process list.
"""
import os, sys, time, glob
from vncdotool import api

SERVER  = os.environ['VNC']
FRAMES  = '/tmp/acrvid'
ICON    = (37, 135)
EMAIL_F = (1023, 370)
PW_F    = (1023, 418)
LOGIN_B = (1023, 478)

SHIFT_SYM = {
    '@':'shift-2','!':'shift-1','#':'shift-3','$':'shift-4','%':'shift-5',
    '^':'shift-6','&':'shift-7','*':'shift-8','(':'shift-9',')':'shift-0',
    '_':'shift-minus','+':'shift-equal','?':'shift-slash',':':'shift-semicolon',
    '"':'shift-apostrophe','<':'shift-comma','>':'shift-period',
    '{':'shift-bracketleft','}':'shift-bracketright','|':'shift-backslash','~':'shift-grave',
}
def keyfor(ch):
    if ch.isupper():
        return ch
    return SHIFT_SYM.get(ch, ch)

os.makedirs(FRAMES, exist_ok=True)
def next_index():
    ex = sorted(glob.glob(os.path.join(FRAMES, 'f*.png')))
    return (int(os.path.basename(ex[-1])[1:6]) + 1) if ex else 0

client = api.connect(SERVER); client.timeout = 30
idx = next_index()
def snap():
    global idx
    client.captureScreen(os.path.join(FRAMES, 'f%05d.png' % idx)); idx += 1
def hold(secs, fps=4):
    end = time.time() + secs
    while time.time() < end:
        t = time.time(); snap()
        dt = 1.0/fps - (time.time() - t)
        if dt > 0: time.sleep(dt)
def type_text(s, every=2):
    for i, ch in enumerate(s, 1):
        client.keyPress(keyfor(ch)); time.sleep(0.05)
        if i % every == 0: snap()
    snap()

phase = sys.argv[1]
secs = float(sys.argv[2]) if len(sys.argv) > 2 else None
if phase == 'launch':
    snap(); snap()
    client.mouseMove(*ICON); time.sleep(0.4); snap()
    client.mousePress(1); time.sleep(0.3); snap()     # select the icon
    client.keyPress('enter')                           # launch
    hold(secs if secs else 32, fps=4)
elif phase == 'login':
    email = sys.stdin.readline().rstrip('\n')
    pw    = sys.stdin.readline().rstrip('\n')
    hold(1.0)
    client.mouseMove(*EMAIL_F); client.mousePress(1); time.sleep(0.3); snap()
    client.keyPress('ctrl-a'); client.keyPress('delete'); time.sleep(0.2); snap()
    type_text(email)
    client.mouseMove(*PW_F); client.mousePress(1); time.sleep(0.3); snap()
    client.keyPress('ctrl-a'); client.keyPress('delete'); time.sleep(0.2); snap()
    type_text(pw)
    hold(1.5)
    client.mouseMove(*LOGIN_B); time.sleep(0.4); snap()
    client.mousePress(1)
    hold(secs if secs else 16, fps=4)

client.disconnect()
try: api.shutdown()
except Exception: pass
print('phase %s done; total frames=%d' % (phase, idx))
