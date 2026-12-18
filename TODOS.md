# glance — open work (TODOs)

_Last updated: 2026-12-16._

glance **turns any software's GUI into a machine-usable API** (readable state +
issuable control) that other programs can consume and drive; it is the adapter,
not the decision-maker. **Kestrel** (the poker brain) is one such consumer — the
first. glance already **reads** a table (seats, board all five streets, pot,
stage, hero cards) and can **act** (fold/call/sized raise) on calibrated
mappings. What's left is mostly about **advancing a live hand end-to-end
hands-off**, calibrating the autonomous navigation, and hardening before
anything runs outside a trusted lab.

North star (keep in mind for every item): make glance operate *any* desktop app
**without per-app mapping**. The intended path is a small, local model at
glance's core — the same shape as Kestrel's model core — so adding an app is
*train once, swap the weights*, not author a new mapping (see
[docs/models.md](docs/models.md)). Prefer fixes that generalize (template-free
recognition, generic control primitives, verify-after-act) over ACR special
cases. Positioning is settled: glance is **integration substrate, not a
computer-use agent** — a general agent (Skydive, Computer Use) is a possible
*consumer* of glance, not a competitor (see docs/README.md).

---

## 1. Live hands-off play (glance ↔ Kestrel) — the current goal

**Status — the connection is built and verified; a full live hand is not.**
A real glance `watch` → Kestrel handshake created a live session (glance's own
code, not a mock), `kestreld check` passes, the connector is auto-discovered,
networking is solved both ways (host ↔ container and Windows-guest ↔
Linux-Kestrel), and `kestreld play` against glance runs clean (`errors:0
outages:0`). What is **not** done is a full hand played end-to-end from a
*live* table: `kestreld play` against a live/static glance produced
`hands:0`, because Kestrel's structured codec rebuilds the betting tree from a
hand's **action history** and a single static `/capture` frame (or even
per-seat current bets) can't advance a hand. The complete path was proven
**offline** via a replay harness feeding a synthesized action log into real
`kestreld` (`hands:5 off_tree:0`, and Kestrel actually 3-bet from glance's
log) — so the pieces work; they just need a real scraped hand instead of a
replay.

- [ ] **Synthesize an action log from live frame deltas.** This is the core gap.
      glance must watch successive frames and emit the action log + pre-blind
      stacks + `hand_id` the codec needs. (`HandTracker` exists and is proven
      offline via the replay harness above; the missing piece is feeding it a
      *real* multi-frame hand from the scraper.)
- [ ] **Read a real ACR hand's progression into the Kestrel shape end-to-end.**
      Gated on a live or multi-frame table. Use a play-money / self-hosted test
      table for validation (see Decisions).
- [ ] **One full live hands-off loop run** (observe → decide → act → verify,
      repeat) — the integration acceptance gate.
- [ ] **Per-seat bet regions (`p*_bet`) in `6max_vm.json`.** `spinz3max` already
      has them; `6max_vm` does not. Needed for the action path on 6-max.

## 2. Flows & autonomous navigation

- [ ] **Capture/calibrate templates for the 23 authored acr flows.** The flows
      (spin/MTT/SNG/cash/omaha/observe + robustness: clear-popups, reconnect,
      maximize, buy-in, leave, logout, device-verify, rebuy, top-up, sit-out,
      unregister, reset) are authored and package-validated, but their anchor
      **templates are not captured yet** (authored-then-calibrate).
- [ ] **Live ACR run of the flows** once templates exist.
- [ ] **Merge the flow definitions to `main`.** Commit `ee01af1` ("acr: add a
      broad set of popup-robust desktop flows") is pushed to
      `acr-flows-kestrel-docs` but not on `main`. Decide: open a PR now, or hold
      until the templates are captured and the flows are proven.

## 3. Recognition & mappings

- [ ] **#22 — ACR rank-glyph coverage.** The 6-max deck (`ranks_6max`) is now
      complete 13/13. Confirm whether the spinz / general coverage this issue
      tracks is also satisfied, then close #22 if done.
- [ ] **Click-on-live-table calibration** — verify the geometry-only click
      targets land correctly on a live (not static-frame) table.
- [ ] _(optional polish)_ Scraper should distinguish "no table" from "table
      present but not in the calibrated/maximized layout" and return a clearer
      error than the generic `table not found`. (The current anchor *refusal*
      on a non-maximized window is correct behavior, just opaque.)
- [ ] **#55 — likely already fixed.** The small-hero-card "suit pip instead of
      rank" bug was fixed and proven in PR #56 (`cmd_harvest` best-region-by-
      synth-match + `rank_floor`). Verify against the issue and close #55.

## 4. Control backends & platform (open issues)

- [ ] **#23 — Validate control backends (Windows / macOS / Qt app) + the
      control plane on real hardware.** (`help wanted`)
- [ ] **#12 — Verify the X11 control backend on a real display.** (`help wanted`)
- [ ] **#54 — Expose a WebSocket push endpoint for connectors.** Kestrel already
      supports WS push; glance currently only serves poll-based `/state`.

## 5. Hardening / security (before exposing beyond the lab)

- [ ] **Add a shared-secret token to the control plane.** `/click`, `/key`,
      `/sequence`, `/act_verify` inject input with **no authentication** today
      (interim mitigation is firewall-scoping only). Add a token before exposing
      the server beyond a trusted lab network.
- [ ] **Tesseract on the serving host.** Needed for stacks/pot OCR. The lab host
      has tesseract 5.3.4; verify/install it on whichever host actually serves
      glance in the live loop (e.g. the Windows guest).
- [ ] **Rotate any exposed burner credentials.**

## 6. Tracking / housekeeping

- [ ] **#13 — Tracking: port the research Python prototype to C++.** Largely
      done; close out any remaining items or the tracking issue itself.
- [ ] **Remote branch cleanup.** ~15 fully-merged branches remain on `origin`
      (the local ones were deleted 2026-12-16). Delete them when convenient;
      they contain no commits that aren't already in `main`.

---

## Decisions for the user (not engineering)

- **Real-money vs. test environment for live validation.** Live SPINZ / cash is
  real money, ScreenShield anti-automation is visible in frames, and there's
  ToS / detection / fairness risk. Recommendation: validate the full loop on a
  play-money or self-hosted test table before anything touches real money.
- **New-device email verification** is required for live observe/login on the
  ACR account used for testing.
