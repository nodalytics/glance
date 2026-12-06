#!/usr/bin/env python3
"""Replay harness: serve glance-shaped /state frames for a sequence of hands so
Kestrel's structured codec (via glance-table-replay-actionlog.yaml) can
reconstruct and COUNT hands -> proves hands>0 for the action-log loop, offline,
no live table, no real money.

Frames mirror glance's REAL /state shape (captured from `glance state`):
  {hand_id, max_players, seats:[{index,cards?,stack,bet,in_hand,start_stack}],
   dealer, pot, my_turn, stage, board, my_cards, sb, bb, actions:[{seat,street,kind,to}]}

The hand: 3-max, hero = seat index 1 (connector me=1) ON THE BUTTON, so hero is
first to act preflop with an EMPTY (trivially consistent) action log -- the codec
posts the blinds itself from button+sb+bb. On each /act_verify the phase advances
to the next hand_id; the codec counts a hand when hand_id changes.
"""
import json
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SB, BB = 10.0, 20.0
# Distinct hero hole cards per hand (so it is unmistakably a new deal, not only
# the hand-id change). Index = hand number - 1.
HOLE = [["Ah", "Kd"], ["Qs", "Qc"], ["Jh", "Td"], ["9c", "9d"], ["As", "Ks"]]

_lock = threading.Lock()
_phase = {"hand": 1, "acts": 0}   # current hand id (1-based); number of acts seen


RAISE_TO = 60.0


def frame(hand_id):
    """A glance /state frame: 3-max, button = seat 3, hero = seat 1 (the SB).
    The button (seat 3) has open-RAISED to 60 preflop, so when it folds to the
    hero the action log is NON-empty and Kestrel's codec must REPLAY that raise
    (not just post blinds) to reach the hero's decision. Blinds sit on SB=button
    +1 and BB=button+2, the convention the empty-log proof already confirmed the
    codec shares with glance.
    """
    hole = HOLE[(hand_id - 1) % len(HOLE)]
    seats = [
        # hero = seat 1 = SB (button+1): posted the small blind, now to act
        {"index": 1, "cards": hole, "stack": 1490.0, "bet": SB,
         "in_hand": True, "start_stack": 1500.0},
        # seat 2 = BB (button+2)
        {"index": 2, "stack": 1480.0, "bet": BB,
         "in_hand": True, "start_stack": 1500.0},
        # seat 3 = button: open-raised to 60
        {"index": 3, "stack": 1440.0, "bet": RAISE_TO,
         "in_hand": True, "start_stack": 1500.0},
    ]
    return {
        "hand_id": hand_id,
        "max_players": 3,
        "seats": seats,
        "dealer": 3,          # button = seat 3 (1-based)
        "pot": SB + BB + RAISE_TO,
        "my_turn": True,      # hero (SB) faces the button's raise
        "stage": "PreFlop",
        "board": [],
        "my_cards": hole,
        "sb": SB,
        "bb": BB,
        # NON-empty action log: the button's open-raise, as glance's HandTracker
        # would synthesize it (seat 3, preflop, raise to 60). The codec replays
        # this to reconstruct the spot.
        "actions": [{"seat": 3, "street": 0, "kind": "raise", "to": RAISE_TO}],
    }


class H(BaseHTTPRequestHandler):
    def _send(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.split("?")[0] == "/state":
            with _lock:
                h = _phase["hand"]
            self._send(frame(h))
        else:
            self._send({"error": "not found"}, 404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(length) if length else b""
        if self.path.split("?")[0] == "/act_verify":
            try:
                body = json.loads(raw or b"{}")
            except Exception:
                body = {}
            with _lock:
                _phase["acts"] += 1
                _phase["hand"] += 1          # advance to the next hand on each act
                h, n = _phase["hand"], _phase["acts"]
            sys.stderr.write("ACT #%d: %s -> now serving hand %d\n" % (n, json.dumps(body), h))
            sys.stderr.flush()
            # mimic glance's /act_verify reply (no "error" field = success)
            self._send({"acted": True, "recaptured": True,
                        "verify": {"satisfied": True, "reason": "replay", "changes": []}})
        else:
            self._send({"error": "not found"}, 404)

    def log_message(self, *a):   # quiet default logging; we log acts ourselves
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
    srv = ThreadingHTTPServer(("0.0.0.0", port), H)
    sys.stderr.write("replay_server on 0.0.0.0:%d\n" % port)
    sys.stderr.flush()
    srv.serve_forever()
