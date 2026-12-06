# Action-log HandTracker (increment 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A pure, stateful `HandTracker` that consumes successive `TableState`s and produces an ordered betting action log + per-seat pre-blind stacks for the current hand, proven with synthetic `TableState` sequences.

**Architecture:** `HandTracker::observe(const TableState&)` is called once per scrape. It detects a new hand (resetting + capturing pre-blind stacks), tracks the street from the board-card count, and attributes each frame-to-frame delta to a `BettingAction`. Frames carry one action each in the common case; the tracker degrades to emitting nothing (never a fabricated action) when it joins mid-hand or reads garbage. This is increment 1 of 3: pure logic only — no server wiring, no JSON, no connector (those are increments 2–3 of the spec).

**Tech Stack:** C++20, header + source in `glance/core/`, unit test in `glance/tools/` (new `glance-handtrackertest` ctest target, following `tools/slumbottest.cpp`).

**Spec:** `docs/superpowers/specs/2026-12-06-action-log-design.md`

## Global Constraints

- C++20; links only `glance_core` (OpenCV core+imgproc); **no new dependencies**.
- Portable: no platform APIs, no `unistd.h`/`popen`/`mkstemp`/hard-coded `/tmp`. `HandTracker` is pure logic over `TableState`.
- Pure/additive: increment 1 changes no existing file's behavior except adding `hand_tracker.cpp` to the `glance_core` source list and two new CMake targets.
- OCR-optional / degrade: when a `Seat::bet` is unread (`std::nullopt`) or `Seat::stack` is `-1`, the tracker must not fabricate — it emits only what it is sure of.
- Anti-goal (spec): when the hand can't be inferred from a clean start, emit **no** actions rather than a fabricated one.
- Exact names (relied on by increment 2): `glance::ActKind { kFold, kCheck, kCall, kBet, kRaise }`; `glance::BettingAction { int seat; int street; ActKind kind; std::optional<double> to; }`; `glance::HandTracker` with `observe` / `reset` / `hand_id` / `actions` / `start_stacks`.
- Commits: no AI attribution (no `Co-Authored-By`, no "Generated with"); on branch `glance-action-log`.

## Review Focus

- **Joined mid-hand:** first `observe()` sees a non-empty board or a bet above the big blind — must start no hand and emit no actions until the board next resets. → Task 4.
- **Unread values:** a seat with `bet == std::nullopt` or `stack == -1` must not be attributed an action or a bogus `start_stack`. → Task 4.
- **Fold with no bet change:** `in_hand` true→false while `bet` unchanged is a fold, and the seat drops out of later street ordering. → Task 2.
- **Two actions between frames (sparse poll):** the street max jumps past one seat's contribution, or several seats changed at once — attribute by clockwise position, never silently drop or mis-order. → Task 3.
- **New hand without an explicit `reset()`:** a fresh deal (hero hole cards change) mid-stream auto-resets; the prior hand's actions are cleared. → Task 1.

---

### Task 1: Data model, new-hand detection, pre-blind stacks, test harness

**Files:**
- Create: `glance/core/include/hand_tracker.h`
- Create: `glance/core/src/hand_tracker.cpp`
- Create: `glance/tools/handtrackertest.cpp`
- Modify: `glance/CMakeLists.txt` (add `core/src/hand_tracker.cpp` to `glance_core` after line 204; add `glance-handtrackertest` executable + `add_test(NAME handtrackertest ...)` following the `slumbottest` block near line 405)

**Interfaces:**
- Produces:
  - `enum class glance::ActKind { kFold, kCheck, kCall, kBet, kRaise };`
  - `struct glance::BettingAction { int seat = 0; int street = 0; ActKind kind = ActKind::kFold; std::optional<double> to; };`
  - `class glance::HandTracker` with `void observe(const TableState&); void reset(); int hand_id() const; const std::vector<BettingAction>& actions() const; const std::vector<std::optional<double>>& start_stacks() const;` (`start_stacks` indexed by seat index, size `max_players`).

- [ ] **Step 1: Write the failing tests** in `glance/tools/handtrackertest.cpp` (CHECK-macro harness and `int main()` returning `failures`, as in `slumbottest.cpp`). A local helper builds a clean 3-max preflop `TableState` (board empty, `small_blind=10`, `big_blind=20`, `dealer_position=1`; seat 0 = hero `{"Ah","Kd"}` stack 280 bet 20; seat 1 stack 290 bet 10; seat 2 stack 280 bet 20; all `in_hand=true`).

```cpp
// A fresh clean-start frame begins hand 1 and captures pre-blind stacks.
HandTracker t;
t.observe(preflop);                 // board empty, only blinds posted
CHECK(t.hand_id() == 1, "clean preflop start -> hand 1");
CHECK(eq(t.start_stacks()[0], 300.0), "seat0 start_stack = stack+bet = 300");
CHECK(eq(t.start_stacks()[1], 300.0), "seat1 start_stack = 300");
CHECK(t.actions().empty(), "no actions attributed yet");
// Same hand observed again: id unchanged.
t.observe(preflop);
CHECK(t.hand_id() == 1, "re-observing the same hand keeps hand 1");
// A new deal (hero cards change, board empty) auto-resets to hand 2.
TableState next = preflop; next.seats[0].cards = {"2c","7d"};
t.observe(next);
CHECK(t.hand_id() == 2, "new hole cards -> hand 2");
CHECK(t.actions().empty(), "new hand clears the action log");
```

- [ ] **Step 2: Build and run to verify it fails** — `cmake --build glance/build --target glance-handtrackertest` then `ctest --test-dir glance/build -R handtrackertest`. Expected: FAIL (compile/link error — `hand_tracker.h` / `HandTracker` undefined).

- [ ] **Step 3: Implement the types and class** in `hand_tracker.h`/`.cpp`. `observe` starts a hand (increment `hand_id`, `reset()` per-hand state, capture `start_stack[seat] = stack + bet` for in-hand seats with both read, record hero `cards`, `street = 0`) only on a **clean start** (board empty); a new-hand signal is hero hole cards differing from the recorded hand (primary) or a board reset to empty (secondary). `actions()` returns empty here — attribution lands in Tasks 2–4. Wire the two CMake targets.

- [ ] **Step 4: Build and run to verify it passes** — `ctest --test-dir glance/build -R handtrackertest`. Expected: PASS.

- [ ] **Step 5: Commit** (`git add glance/core/include/hand_tracker.h glance/core/src/hand_tracker.cpp glance/tools/handtrackertest.cpp glance/CMakeLists.txt`).

---

### Task 2: Single-street attribution — bet, raise, call, fold

**Files:**
- Modify: `glance/core/src/hand_tracker.cpp`
- Modify: `glance/tools/handtrackertest.cpp`

**Interfaces:**
- Consumes: Task 1's `HandTracker`, `BettingAction`, `ActKind`.

- [ ] **Step 1: Write the failing tests.** Feed preflop sequences (one action per frame) and assert `actions()`:

```cpp
// Button (seat2) raises to 60, SB (seat1) folds, BB/hero (seat0) calls 60.
// Frames: start -> seat2 bet 60 -> seat1 out -> seat0 bet 60.
CHECK(acts[0] == A(2, 0, ActKind::kRaise, 60), "seat2 raises to 60 preflop");
CHECK(acts[1] == A(1, 0, ActKind::kFold,  {}), "seat1 folds");
CHECK(acts[2] == A(0, 0, ActKind::kCall,  60), "seat0 calls 60");

// 3-bet: seat2 raises to 60, seat0 re-raises to 180, seat2 calls 180.
CHECK(bets[0] == A(2, 0, ActKind::kRaise, 60),  "open raise to 60");
CHECK(bets[1] == A(0, 0, ActKind::kRaise, 180), "3-bet to 180");
CHECK(bets[2] == A(2, 0, ActKind::kCall,  180), "call the 3-bet");
```
(`A(seat,street,kind,to)` and `==` on `BettingAction` are test-local helpers; `{}` = no `to`.)

- [ ] **Step 2: Build and run to verify it fails** — `ctest --test-dir glance/build -R handtrackertest`. Expected: FAIL (actions empty / wrong).

- [ ] **Step 3: Implement single-street attribution.** Track `street_max` (highest street bet seen). Per `observe`, per seat vs its last street bet: `in_hand` lost ⇒ `kFold`; bet rose above `street_max` ⇒ `kBet` (prev max 0) or `kRaise`, update `street_max`, `to = new bet`; bet rose to equal `street_max` ⇒ `kCall`, `to = new bet`. Append in the order deltas are observed across frames.

- [ ] **Step 4: Build and run to verify it passes.** Expected: PASS (Task 1 tests still green).

- [ ] **Step 5: Commit.**

---

### Task 3: Street transitions, check-around, and multi-action frames

**Files:**
- Modify: `glance/core/src/hand_tracker.cpp`
- Modify: `glance/tools/handtrackertest.cpp`

**Interfaces:**
- Consumes: Tasks 1–2.

- [ ] **Step 1: Write the failing tests.**

```cpp
// Street index tracks the board-card count across a hand.
// board {} -> flop {3} -> turn {4} -> river {5} : actions carry street 0,1,2,3.

// Check-around flop: preflop resolved heads-up (seats 0,2 in), flop shows 3
// cards with both bets 0, then the turn card appears -> both checked the flop.
CHECK(has(acts, A(0,1,ActKind::kCheck,{})), "hero checks flop");
CHECK(has(acts, A(2,1,ActKind::kCheck,{})), "villain checks flop");

// Flop bet + call emit at street 1 with the new bets.
CHECK(has(acts, A(2,1,ActKind::kBet, 40)), "seat2 bets 40 on the flop");
CHECK(has(acts, A(0,1,ActKind::kCall,40)), "hero calls 40 on the flop");

// Two actions in one frame (sparse poll): between frames both opponents fold.
// Both folds appear, ordered clockwise from first-to-act.
CHECK(order_of(acts, 1) < order_of(acts, 2), "sparse folds ordered by position");
```

- [ ] **Step 2: Build and run to verify it fails.** Expected: FAIL.

- [ ] **Step 3: Implement streets + checks + gap ordering.** Street = index of board count in `{0,3,4,5}`; on an increase, advance street and reset per-seat street-bet baselines + `street_max` to 0. When a street advances with `street_max == 0`, emit `kCheck` for each still-in-hand seat of the completed street, in clockwise order from first-to-act (`dealer_position` + hold'em order; seat-index order when `dealer_position` is unread). When one frame shows several seats changed, attribute each and order them clockwise from first-to-act.

- [ ] **Step 4: Build and run to verify it passes.** Expected: PASS (Tasks 1–2 green).

- [ ] **Step 5: Commit.**

---

### Task 4: Degrade — mid-hand join and unread values

**Files:**
- Modify: `glance/core/src/hand_tracker.cpp`
- Modify: `glance/tools/handtrackertest.cpp`

**Interfaces:**
- Consumes: Tasks 1–3.

- [ ] **Step 1: Write the failing tests.**

```cpp
// First frame is mid-hand (flop already out): start no hand, emit nothing.
HandTracker t; t.observe(flop_first_frame);
CHECK(t.hand_id() == 0, "joined mid-hand -> no hand started");
CHECK(t.actions().empty(), "joined mid-hand -> no fabricated actions");
// After a clean new deal, it tracks normally.
t.observe(clean_preflop);
CHECK(t.hand_id() == 1, "recovers on the next clean deal");

// Preflop start with a seat bet above the big blind -> also a mid-hand join.
HandTracker u; u.observe(preflop_with_raise_already_in);
CHECK(u.hand_id() == 0, "pre-action already present -> no clean start");

// Unread bet: a seat with bet == nullopt is attributed no action and no start_stack.
CHECK(!v.start_stacks()[2].has_value(), "unread seat has no start_stack");
CHECK(count_for_seat(v.actions(), 2) == 0, "unread seat gets no action");
```

- [ ] **Step 2: Build and run to verify it fails.** Expected: FAIL.

- [ ] **Step 3: Implement the degrade rules.** A clean start requires board empty **and** no seat bet above `big_blind` (when `big_blind` is read); otherwise treat the frame as a mid-hand join — `hand_id` stays 0, `actions()` empty — until the board next resets to empty. A seat with `bet == std::nullopt` or `stack == -1` is skipped for `start_stacks` and never attributed an action.

- [ ] **Step 4: Build and run to verify it passes.** Expected: PASS (Tasks 1–3 green).

- [ ] **Step 5: Commit.**

---

## Done when

All four tasks committed; `ctest --test-dir glance/build -R handtrackertest` green and the full `ctest --test-dir glance/build` suite still green. Increment 2 (emit `actions` + `start_stack` in `to_json`/`/state`) and increment 3 (connector + loop proof) are separate plans.
