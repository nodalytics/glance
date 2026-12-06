# Kestrel + ACR live-play observations

Working notes gathered while driving the ACR burner account on the VM and
querying Kestrel for advice, so we can **improve Kestrel + the glance↔Kestrel
integration later**. Deidentified: no account name, email, creds, or hosts.
Lab/Kestrel access details live in `.secrets/` (gitignored).

Started 2026-12-03. Kestrel **v0.5.6** (lab container, REST `127.0.0.1:8890`
loopback = no token).

## 1. Kestrel API surface (what it exposes)

| route | verb | returns / notes |
|-------|------|-----------------|
| `/v1/health` | GET | `{ok, playing, tables, version}` — `playing`/`tables` = live session count |
| `/v1/connectors` | GET | loaded connectors (openpoker, pokerpi, slumbot, testplatform, testplatform-mtt, testplatform-ws). **glance-table / glance are NOT here** — they live in `research/kestrel/`, loaded only when passed to a session/`play` |
| `/v1/sessions` | GET | list; each has `connector, kind, model, players, status, summary[]` |
| `/v1/sessions/{id}` | GET | **full table state incl. `state.choices[].advice`** (see §2) |
| `/v1/sessions` | POST | `{connector[,hands]}` → `201 {id}` |
| `/v1/sessions/{id}` | DELETE | end a session |
| `/v1/decide` | POST | **direct advice — VALIDATED** (see §2b). `{game:"ninemax", players, button, me, sb, bb, hole, board, actions}` → per-action `prob`/`q_bb` |

CLI (`kestreld`): `list luck models mcp check db play serve start`. No `decide`
subcommand. `kestreld mcp` runs an **MCP server for LLMs/agents** (http 8790,
ws 8791, tcp 8792 JSON-RPC) — a candidate path for an agent to ask Kestrel for
moves. Caveat: on the lab it warns "heads-up data pack not installed
(/data/kestrel/pack)" and "database … unable to open" (runs files-only).

## 2. The advice mechanism (the gold)

`GET /v1/sessions/{id}` → `state` is the structured spot. Per legal action it
gives an **`advice` weight 0.0–1.0** (the recommendation), plus rich context:

- `choices[]`: `{label, slot, advice}` — labels include sized raises
  (`"raise to 2"`, `"raise to 2.5"`, `"raise to 3"`, `"all-in 12.9"`), `fold`,
  `check`, `call`. **`advice` is Kestrel's move recommendation.**
- `seats[]`: `{name, pos, seat, stack_bb, in_bb, folded, allin, hole, icm, you}`
  — note **`icm` per seat** (tournament equity) and `hole` for `you`.
- `pot_bb, street, level, players_left, pos, board[], log[]` (recent actions
  with `{name, pos, action, street}`), `actor`, `type` (e.g.
  `practice_your_turn`).

So to "use Kestrel for advice" on a live ACR hand we can either (a) drive a
real **structured-connector** session (glance serves `/grab`, Kestrel plays via
`glance-table.yaml`), or (b) build a 9-max state and `POST /v1/decide`. Path (a)
is the project's real integration and needs the live mapping working.

## 2b. `/v1/decide` — validated request/response (path b)

Source: `connectors/src/server.cpp:896` + `core/src/ninemax_spot.cpp:72`
(`NMSpot::from_json`). Query from the lab container (loopback, no token):

```
echo '<json>' | docker exec -i kestrel-kestrel-1 \
  curl -s -X POST http://127.0.0.1:8890/v1/decide -H 'Content-Type: application/json' --data @-
```

Request body (stacks/blinds in **table chips**, the model scales to bb itself):
```json
{"game":"ninemax",
 "players":[{"id":"BTN","stack":300},{"id":"SB","stack":300},{"id":"BB","stack":300}],
 "button":"BTN","me":"BTN","sb":10,"bb":20,
 "hole":["Ah","Kd"],"board":[],
 "actions":[{"player":"SB","street":0,"kind":"raise","to":40}],   // optional history
 "payouts":[],"players_left":3,                                   // optional ICM/MTT
 "model":"nm51","solver":"none"}                                  // optional
```
Response: `{options:[{action,to,add,prob,slot,label,q_bb}], value_bb, model,
view:{seats[].icm,...}}`. **`prob` = Kestrel's move weight** (the recommendation
is the mix / the top-prob action), **`q_bb` = that action's EV in bb**,
`value_bb` = the spot's EV, `view` echoes the parsed state incl. per-seat ICM.
This is the exact shape glance would build from a scraped ACR table.

## 3. What Kestrel is doing right now (practice mode)

Observed live session (id 1): `kind: practice`, `connector: practice`,
`model: nm46`, 9-max, `human: true`, hands 9/2000. A **human player ("You")
plays vs 8 Kestrel bots** ("Kestrel 2".."Kestrel 9"); one bot busted 9th for a
$0.02 prize. It is a built-in **training table that serves advice to the human**
each turn — the same advice surface in §2. Stacks (bb): You 12.9; bots 9.71 /
59.36 / 26.73 / 16.17 / 0 / 13.2 / 21.89 / 33.93. ICM is tracked per seat.

## 4. ACR side (cross-ref)

- Flows + login/lobby/observe navigation: documented in
  `glance/packages/acr/README.md` (## Flows). Login coords validated live.
- **Native frame capture** (mapping-grade, pixel-exact 1280×800): lab
  `vncdo -s 172.18.0.2::5900 capture out.png` → `rsync` back. The noVNC
  screenshot is a ~913-wide downscale; use vncdo for anything measured.
- VM = 1280×800; existing `6max.json` is 1600×899 → a new VM mapping is needed.
- #22 gap: hero-can-bet action bar (check/raise/bet_field) needs a seat = buy-in.

## 5. Decision log — spot → Kestrel advice → my call → outcome

Format per hero decision. "My call" = what I (the agent) would do and why,
**compared to Kestrel**; "Outcome" filled after the hand resolves.

| # | source | spot (pos, hole, board, stack bb, pot bb) | Kestrel advice | My call (+why) | agree? | outcome |
|---|--------|-------------------------------------------|----------------|----------------|--------|---------|
| 0 | practice obs | HJ, 9h3d, preflop, 12.9bb, pot 2.5 | **fold** (1.0) | fold — 93o from HJ at 12.9bb is a clear fold | ✓ | — |
| 1 | /v1/decide test | BTN, AhKd, preflop folded-to, 15bb, 3-handed | **raise** (to-3x 0.48 / 2.5x 0.33 / 2x 0.19; never fold/shove), value_bb 2.01 | raise — AKo BTN 15bb 3-max is a std open; I'd lean a bit more all-in-ish but a 2.5–3x raise is clearly right | ✓ | — |
| 2 | **LIVE ACR** spin#2 | BB, 5d4c, preflop limped pot (SB completed, BTN folded), 14bb | **check** (0.628; 2.5x 0.295; 2x 0.077), value_bb 0.423 — queried live via /v1/decide while the action bar was up | check — 54o closing the action in a limped BB, see a cheap flop | ✓ | checked; saw flop 9d8s3d |
| 3 | LIVE ACR spin#2 | BB, 5d4c on 9d8s3d, facing SB bet 30 into pot 40, 14bb | *pending — lab SSH rate-limit blip during query; retry* | marginal call — gut-shot (6/7) + backdoor diamond draw, laying ~2.3:1; lean call, fold also fine | ? | auto-folded (hyper timer), then sat out |

Live-query mechanics: read the spot off the native frame (`f_000030.png` preflop,
`f_000100.png` flop), build the §2b JSON, `POST /v1/decide`. The whole action
bar stays up ~15 s, enough for one query. This is exactly what glance will
automate (scrape → build state → ask Kestrel → click).

(ACR live hands appended below as played.)

## 6. Live-play findings (2026-12-03)

- **$0.25 Spinz played (burner): lost, −$0.25 → bal $10.01.** 3-max hyper-turbo,
  winner-take-all $0.50; busted 2nd (7c5s all-in < Kd9d).
- **Hyper-turbo is the wrong vehicle for agent play over noVNC.** The ~15s
  per-decision timer is shorter than my screenshot→read→decide→click loop, so I
  was repeatedly auto-folded and **sat out** ("I Am Back"), then blinded from 300
  to 15 chips. I never reached a genuine buttons-up decision with chips behind,
  so the **hero action bar (#22) was NOT cleanly captured**. Fix: use a
  **regular-speed** game (30–60s time bank), or — the real design — let **glance
  drive natively in-VM** (fast win32 clicks + scrape), with Kestrel deciding.
- **Session recorded**: `~/vmrec/session.mp4` on the lab (827 native 1280×800
  frames @2fps, encoded 12fps). Recorder = a lab loop of `vncdo capture`; frames
  double as mapping-grade stills. Pulled to the session scratchpad.
- Native capture confirmed mapping-grade (`vm_native_layout.png`, 1280×800).
