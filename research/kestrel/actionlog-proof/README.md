# Action-log loop proof — `hands > 0`

This directory proves that glance's synthesized betting **action log** lets
Kestrel's structured codec reconstruct **and complete** hands — the thing that
was stuck at `hands:0` before the action-log work (`glance-action-log` branch).

## What was broken

Kestrel's structured codec rebuilds each hand from a betting **action history**
plus **pre-blind stacks**, and it delimits/counts hands by a **hand id** that
changes between hands (see the Kestrel repo `connectors/src/session.cpp`
`close_hand`, and `connectors/testplatform.yaml` / `pokerpi.yaml`, which map
`hand:` and `actions:`). The original `glance-table.yaml` mapped only a
per-frame snapshot (current stacks/pot) and **no hand id and no action log**, so
Kestrel polled cleanly (`errors:0`) but completed **0 hands** — it had nothing
to reconstruct and no hand boundary to count.

glance now emits, additively, in `/state` (and the `/grab` reply):

- `hand_id` — `HandTracker`'s per-hand counter (0 = no clean-started hand)
- `actions` — `[{seat, street, kind, to}]`, synthesized across frames (blinds skipped)
- per-seat `start_stack` — pre-blind stacks

and `research/kestrel/glance-table-replay-actionlog.yaml` maps all three
(`hand: /hand_id`, `actions: /actions`, `players.stack: /start_stack`).

## The proof

`replay_server.py` is an offline harness (no live table, no real money). It
serves glance-**shaped** `/state` frames (field names taken from a real
`glance state` capture) for a sequence of hands, advancing `hand_id` on each
`/act_verify`. Kestrel plays it through the replay connector.

Run (on the lab; the Kestrel container reaches the host via the
`kestrel_default` bridge gateway `172.19.0.1`):

```sh
python3 replay_server.py 8099 &                      # on the lab host, 0.0.0.0:8099
docker cp glance-table-replay-actionlog.yaml kestrel-kestrel-1:/tmp/conn.yaml
docker exec kestrel-kestrel-1 /opt/kestrel/bin/kestreld check /tmp/conn.yaml
docker exec kestrel-kestrel-1 /opt/kestrel/bin/kestreld play /tmp/conn.yaml \
    --out /tmp/aout --hands 5 \
    --model /data/kestrel/models/nm46 --pack /data/pack --db off --solver none
```

### Results (2026-12-06, Kestrel `kestrel:local`, model nm46)

- **Empty preflop log** (hero on the button, first to act):
  `{"hands":2,"off_tree":0,"errors":0,"outages":0}` — proves hand-id counting +
  pre-blind stacks + the pipeline.
- **Non-empty action log** (button open-raises to 60; hero in the SB faces it;
  `actions:[{seat:3,street:0,kind:raise,to:60}]`): `{"hands":5,"off_tree":0,
  "errors":0,"outages":0}` — the codec **replayed glance's logged raise** with
  zero errors and Kestrel made real decisions (3-bet AhKd/QsQc to 180, call
  others). `off_tree:0` == every spot was reconstructed cleanly from the log.

`off_tree:0` with button=seat1 and blinds on seats 2/3 also **confirms the
codec's seat convention matches glance's** (SB = button+1, increasing seat
index = direction of play) — the previously-unverified assumption in
`core/hand_tracker.cpp` (`first_to_act`).

## Scope / what this does NOT prove

These frames are glance's JSON **shape** with **synthetic** hand values, not
frames scraped from real ACR pixels. This proves the action-log format +
connector + Kestrel codec complete hands. It does **not** prove glance's scraper
reads a real ACR hand's progression into that shape — that needs a captured
multi-frame single-hand sequence or a live table (real money), and remains the
one open gate before a live hands-off loop.
