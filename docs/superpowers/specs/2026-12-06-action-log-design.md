# Action-log synthesis in glance — design

## Intent and why

Kestrel's structured codec reconstructs each hand from a betting **action log**
(`actions: {player, street, kind, to}`) plus **pre-blind stacks**; it derives
every contribution from that log and ignores a current-`bet` field (see
`research/kestrel/pokerpi.yaml` / `testplatform.yaml`, which map `/action_log`).
glance emits only stateless per-frame snapshots, so Kestrel polls it cleanly
(`errors:0, outages:0`) but completes **0 hands** — it has no hand to
reconstruct. This feature makes glance **synthesize the action log** (and
pre-blind stacks) by tracking a hand across successive scrapes, closing the last
gap to a hands-off glance → Kestrel loop. It is squarely glance's "eyes" job:
report what happened at the table.

## Goals

- A stateful `HandTracker` that consumes successive `TableState`s and produces
  an ordered betting action log for the current hand, plus per-seat pre-blind
  stacks.
- Emit the log + start stacks in glance's state JSON (`/state`, `/grab`),
  **additively** — existing fields and shapes are unchanged.
- A Kestrel connector mapping that feeds the log so `kestreld play` advances and
  completes hands on a live or replayed progression.
- **Pure, unit-tested inference** (TDD with synthetic `TableState` sequences): the
  logic is provable with no live table.

## Non-goals

- No change to Kestrel (it is a prebuilt binary).
- Not the Slumbot / heads-up action path (`slumbot_action.*`, separate plane).
- Not perfect reconstruction under arbitrarily sparse polling (see Limitation).

## Anti-goals (a failure even if it "works")

- Feeding the brain a **fictitious** action texture — e.g. labelling a 3-bet pot
  as a limped pot. A wrong story is worse than no play. When the progression
  can't be inferred, the tracker emits **no actions** (Kestrel just keeps
  observing) rather than fabricating one.

## Constraints

- glance stays small/fast: the tracker is pure C++ over the existing
  `TableState`, no new dependencies, no platform APIs (portable).
- Additive JSON (existing consumers unaffected).
- OCR-optional: bets/stacks come from OCR; when a value is unread the tracker
  degrades (emits only what it is sure of) rather than guessing.

## Approaches

- **A — delta-tracker (chosen).** Diff successive scrapes; attribute each
  observed change to an action (seat / street / kind / to); order within a
  street by observed max-bet transitions across frames plus clockwise position.
  Matches real play, needs no Kestrel change, and is unit-testable with synthetic
  sequences.
- **B — reconstruction-lite (rejected).** Fabricate a current-contributions log
  each frame ("everyone called to X"). Robust to sparse polling but feeds a
  fiction — violates the anti-goal; unsafe for real games.
- **C — snapshot codec in Kestrel (rejected).** Kestrel is a prebuilt binary; we
  can't change its codec.

## Design

### Data model

```
enum class ActKind { kFold, kCheck, kCall, kBet, kRaise };
struct BettingAction { int seat; int street; ActKind kind; std::optional<double> to; };
```
Blinds/antes are **not** actions — the codec posts them from `sb`/`bb`/`ante` +
button. `to` is the street total the actor is now in for (omitted when unread).

### HandTracker (new, `core/`)

Per-hand state: `hand_id`, `street`, per-seat `{ last street_bet, in_hand,
start_stack }`, blinds, and the ordered action list.

```
void   observe(const TableState&);   // update state, append inferred actions
const std::vector<BettingAction>& actions() const;
// pre-blind stack per seat (start_stack), for the connector's players.stack
void   reset();                      // also triggered internally on a new hand
```

### Inference rules

- **New hand:** hero hole cards change, or the board resets 5→0 on a fresh deal
  (pot ≈ blinds). On a new hand: `reset()`, capture `start_stack[seat] =
  stack + bet` (blinds are already posted at hand start), `street = 0`.
- **Street:** board count `{0,3,4,5}` → street `{0,1,2,3}`. On an increase: new
  street; per-street bet baselines → 0.
- **Per-frame attribution** (walk clockwise from first-to-act):
  - `in_hand` → not `in_hand` ⇒ **fold**.
  - `street_bet` rose to a new table max ⇒ **bet** (prev max 0) or **raise**
    (`to` = new amount).
  - `street_bet` rose to equal the current max ⇒ **call**.
  - bet unchanged, still in, and the acting frontier has passed the seat ⇒
    **check** (max 0) or an already-recorded call.
  - Ordering within a street follows observed max-bet transitions across frames;
    calls/checks between raises are placed by clockwise position.
- **Degrade:** when bets/stacks are unread or a jump can't be attributed, emit
  only the sure actions and mark the hand incomplete (emit no `actions` rather
  than fabricate).

### Output (additive)

When the tracker has a current hand, `to_json(TableState)` adds:
- `actions`: `[{seat, street, kind, to}]`
- each seat gains `start_stack` (pre-blind).

### Where it lives

A `HandTracker` owned by the scrape service; `observe()` is called after each
successful scrape (`/grab`, `/capture`). One tracker per served mapping; reset on
new-hand detection.

### Connector

A `glance-table` revision maps
`actions: {at: /actions, items: {player: /seat, street: /street, kind: /kind, to: /to}}`
and `players.stack: /start_stack`. The current connector is left unchanged.

## Increments

1. **HandTracker pure logic** (this increment): TDD with synthetic `TableState`
   sequences — preflop limp, single raise + calls, 3-bet, fold-outs, multi-street
   checks, new-hand reset. Deliverable: the component + tests; no server change.
2. Wire into the scrape service; emit `actions` + `start_stack` in the JSON.
3. Connector revision + loop proof on a replayed/live progression.

## Limitation

A *fully* played hand still needs either a live table (ACR is real-money —
declined) or a captured single-hand frame sequence. Increments 1–2 are provable
without one; increment 3's live proof is gated on a table. Under very sparse
polling relative to play speed, two actions between frames may be mis-ordered —
mitigated by the 250 ms poll + clockwise ordering, and by the degrade rule.

## Builder-level calls (settled here)

- New-hand signal priority: **hole-card change primary**, pot-reset secondary.
- Unread amount: **omit `to`** (don't emit 0).
- No compact string form (slumbot-style) in this feature.
