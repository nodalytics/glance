# glance ↔ Kestrel

Two sibling C++ projects that together play a real desktop poker client hands-off:

| | Role | Does | Does **not** |
|---|---|---|---|
| **glance** (this repo) | eyes + hands | reads the screen, clicks; handles the lobby, navigation, buy-ins, popups, device verification, launching | decide how to play |
| **[Kestrel](../../../kestrel)** | the brain | decides and plays (9-max tournaments + heads-up), logs hands, reports results | read screens or click |

Kestrel states this outright: *"It has no screen reading and no clicking, so it cannot drive a desktop poker client."* glance is exactly that missing half. Kestrel reaches platforms through **connector files** describing an API; `glance.yaml` here is the connector that makes glance one of those platforms.

## The division of labour

glance **abstracts away everything that is not table play.** Kestrel never sees the
lobby, a promo dialog, a tournament-registration flow or a verification screen —
only "it's your turn, here is the state, give me an action." All the messy
desktop-client handling stays on glance's side (the `acr` package flows).

```
   human/glance drives lobby → buy-in → table opens
                 │
   glance watch detects a playable table
                 │  provision:  POST /v1/sessions {connector:"glance"}      (glance → Kestrel)
                 ▼
            ┌──────────┐   new_hand / act  (Kestrel → glance)   ┌──────────┐
            │ Kestrel  │ ───────────────────────────────────▶  │  glance  │ ──▶ clicks ACR
            │ (decide) │ ◀───────────────────────────────────  │ (scrape) │ ◀── reads ACR
            └──────────┘   state: cards, board, client_pos      └──────────┘
                 │
   table closes → glance → DELETE /v1/sessions/{id}             (glance → Kestrel)
```

Two API directions, both already present:
- **Kestrel → glance** (play): Kestrel calls glance's Slumbot-mirroring plane
  (`/login`, `/new_hand`, `/act`). This is what `glance.yaml` describes.
- **glance → Kestrel** (provision): on `table_opened`/`table_closed`, glance
  starts/stops a Kestrel session via `POST`/`DELETE /v1/sessions`. Not yet wired
  in glance — see "Next" below.

## Run it (manual, today)

```bash
# 1. glance: serve the ACR package (default 127.0.0.1:8000), get a table anchored
glance serve --package acr
#    …open a table so a frame is grabbed (glance watch, or POST /grab)

# 2. Kestrel: play through the connector
kestreld check research/kestrel/glance.yaml          # show hosts + KESTREL_* vars
kestreld play  research/kestrel/glance.yaml --hands 100 --out sessions/glance
```

To provision through the running Kestrel daemon instead (connector must be loaded
from a Kestrel connector dir, e.g. `~/.config/kestrel/connectors/glance.yaml`):

```bash
curl -s -H "X-Kestrel-Token: $KESTREL_TOKEN" \
     -d '{"connector":"glance","hands":100}' \
     http://127.0.0.1:8890/v1/sessions          # lab Kestrel; see .secrets/kestrel.md
```

The running Kestrel instance (lab), its public access link and token are in
`.secrets/kestrel.md` (gitignored — the token is a secret).

## Connectors here

| File | Codec | Covers | Status |
|---|---|---|---|
| `glance.yaml` | acpc | heads-up (Slumbot-shaped `/login`,`/new_hand`,`/act`) | `kestreld check` ✓ |
| `glance-table.yaml` | structured | **2 → MTT** (poll `/grab`, act on `/act_verify`) | `kestreld check` ✓ — the primary |

## Done (Increments A & B)

- **A — structured connector + state.** `TableState`/`to_json` already emit
  seats+stacks, button (`dealer`), `pot`, `my_turn`, `call`/`raise`, `stage`,
  `board`, `my_cards`; `glance-table.yaml` maps straight onto them and is
  seat-count-agnostic, so one file spans heads-up → MTT (a 9-max model plays any
  2–9 seated). Validated with `kestreld check`.
- **B — bet sizing.** `glance/core/{include,src}/act_steps.*` translates an action
  (+ raise-TO amount, table chips) into the control steps: a sized raise/bet does
  `bet_field` → type amount → click; everything else is one click. Unit-tested by
  `glance-acttest` (RED→GREEN, 9 cases). `POST /act_verify` now honours `amount`
  and still runs the act→observe→confirm loop.

## Remaining gaps

1. **ACR UI mapping (Increment C — needs your 1600×899 frames, #22).**
   `packages/acr/mappings/6max.json` wires only `call`/`fold`. `check`, `raise`
   and a **`bet_field`** (the bet box `act_steps` types into) must be added, or
   Kestrel asking for them returns *"the mapping has no … action"* / the sized
   raise errors. The engine side (A, B) is ready and waits only on this mapping.
2. **MTT field state.** Per-table play works; full ICM needs players-left +
   stacks + the payout ladder, which a single table can't show. glance can supply
   it from the tournament lobby/HUD it already abstracts — the connector already
   wires `sb`/`bb`/`ante`/`payouts`/`place`/`prize` (absent until glance scrapes
   them). Kestrel's own MTT support (in progress) + a multi-table test platform
   are the other half.
3. **No per-hand result.** A real table doesn't report `winnings`; Kestrel's
   bb/100 reporting would need stack-delta derivation on glance's side.

## Next (to make it full-auto)

- Increment C: harvest the ACR frames (#22) and map `check`/`raise`/`bet_field`.
- `glance watch --kestrel <url> --kestrel-token … --connector glance-table`: on
  `table_opened` call `POST /v1/sessions`, on `table_closed` `DELETE
  /v1/sessions/{id}` — the provisioning arrow above.
- Feed MTT field state from the tournament UI glance abstracts.

This folder holds the connectors *for now*; once the pipe is proven they can
graduate into Kestrel's own `connectors/` (or a glance package asset).
