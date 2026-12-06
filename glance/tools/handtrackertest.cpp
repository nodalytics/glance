// Unit tests for HandTracker (core/hand_tracker.h): synthetic TableState
// sequences drive observe() and assert the inferred betting action log,
// per-seat pre-blind stacks, and new-hand detection. Pure logic -- no OCR,
// no display, no network -- so it runs on every platform.

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "hand_tracker.h"
#include "hand_tracker_json.h"
#include "scraper.h"

using glance::ActKind;
using glance::BettingAction;
using glance::HandTracker;
using glance::Seat;
using glance::TableState;

static int failures = 0;

#define CHECK(cond, msg)                \
  do {                                  \
    if (cond) {                         \
      std::printf("  ok: %s\n", msg);   \
    } else {                            \
      std::printf("  FAIL: %s\n", msg); \
      ++failures;                       \
    }                                   \
    std::fflush(stdout);                \
  } while (0)

static bool eq(const std::optional<double>& a, double b) {
  return a.has_value() && std::abs(*a - b) < 1e-9;
}

// Build one seat. in_hand defaults true; bet is optional (nullopt = unread).
static Seat mkseat(int idx, double stack, std::optional<double> bet,
                   std::vector<std::string> cards = {}, bool in_hand = true) {
  Seat s;
  s.index = idx;
  s.stack = stack;
  s.bet = bet;
  s.cards = std::move(cards);
  s.in_hand = in_hand;
  return s;
}

// A clean 3-max preflop frame: board empty, blinds posted (SB=seat1=10,
// BB/hero=seat0=20, button=seat2=20 posted to match), nobody has acted yet.
static TableState clean_preflop() {
  TableState s;
  s.max_players = 3;
  s.small_blind = 10;
  s.big_blind = 20;
  s.dealer_position = 1;
  s.seats = {
      mkseat(0, 280, 20, {"Ah", "Kd"}),  // hero
      mkseat(1, 290, 10),
      mkseat(2, 280, 20),
  };
  return s;
}

// Action equality for the assertions below (compares seat/street/kind/to).
namespace glance {
static bool operator==(const BettingAction& a, const BettingAction& b) {
  if (a.seat != b.seat || a.street != b.street || a.kind != b.kind) return false;
  if (a.to.has_value() != b.to.has_value()) return false;
  if (a.to.has_value() && std::abs(*a.to - *b.to) > 1e-9) return false;
  return true;
}
}  // namespace glance

static BettingAction A(int seat, int street, ActKind kind, std::optional<double> to) {
  return BettingAction{seat, street, kind, to};
}

// A clean 3-max preflop baseline consistent with HandTracker's seat-rotation
// convention (increasing seat index = order of play): button=seat2, SB=seat0
// =hero (posts 10), BB=seat1 (posts 20). Nobody has acted; the blinds are the
// baseline bets. (The convention is an assumption to verify against real ACR.)
static TableState pf_base(std::vector<std::string> hero_cards) {
  TableState s;
  s.max_players = 3;
  s.small_blind = 10;
  s.big_blind = 20;
  s.dealer_position = 2;
  s.seats = {
      mkseat(0, 290, 10, std::move(hero_cards)),  // SB / hero
      mkseat(1, 280, 20),                         // BB
      mkseat(2, 300, 0),                          // button
  };
  return s;
}

// Does the action log contain this exact action?
static bool has(const std::vector<BettingAction>& v, const BettingAction& want) {
  for (const BettingAction& a : v) {
    if (a == want) return true;
  }
  return false;
}

// Index of a seat's fold in the log (large sentinel if it never folded).
static int fold_order(const std::vector<BettingAction>& v, int seat) {
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (v[i].seat == seat && v[i].kind == ActKind::kFold) return static_cast<int>(i);
  }
  return 1 << 30;
}

// Number of actions attributed to a seat.
static int count_for_seat(const std::vector<BettingAction>& v, int seat) {
  int c = 0;
  for (const BettingAction& a : v) {
    if (a.seat == seat) ++c;
  }
  return c;
}

int main() {
  std::printf("handtrackertest: new-hand detection + pre-blind stacks\n");
  {
    const TableState preflop = clean_preflop();
    HandTracker t;
    t.observe(preflop);  // board empty, only blinds posted
    CHECK(t.hand_id() == 1, "clean preflop start -> hand 1");
    CHECK(eq(t.start_stacks()[0], 300.0), "seat0 start_stack = stack+bet = 300");
    CHECK(eq(t.start_stacks()[1], 300.0), "seat1 start_stack = 300");
    CHECK(t.actions().empty(), "no actions attributed yet");

    t.observe(preflop);
    CHECK(t.hand_id() == 1, "re-observing the same hand keeps hand 1");

    TableState next = preflop;
    next.seats[0].cards = {"2c", "7d"};
    t.observe(next);
    CHECK(t.hand_id() == 2, "new hole cards -> hand 2");
    CHECK(t.actions().empty(), "new hand clears the action log");
  }

  std::printf("handtrackertest: single-street attribution\n");
  {
    // Button (seat2) raises to 60, SB (seat1) folds, BB/hero (seat0) calls 60.
    HandTracker t;
    TableState f = pf_base({"Ah", "Kd"});
    t.observe(f);                              // baseline: blinds only
    f.seats[2].bet = 60;    t.observe(f);      // button raises to 60
    f.seats[1].in_hand = false; t.observe(f);  // SB folds
    f.seats[0].bet = 60;    t.observe(f);      // BB calls 60
    const auto& acts = t.actions();
    CHECK(acts.size() == 3, "scenario1: three actions");
    CHECK(acts.size() == 3 && acts[0] == A(2, 0, ActKind::kRaise, 60), "seat2 raises to 60 preflop");
    CHECK(acts.size() == 3 && acts[1] == A(1, 0, ActKind::kFold, {}), "seat1 folds");
    CHECK(acts.size() == 3 && acts[2] == A(0, 0, ActKind::kCall, 60), "seat0 calls 60");
  }
  {
    // 3-bet: seat2 opens to 60, seat0 (hero) re-raises to 180, seat2 calls 180.
    HandTracker u;
    TableState g = pf_base({"Qs", "Qd"});
    u.observe(g);
    g.seats[2].bet = 60;  u.observe(g);
    g.seats[0].bet = 180; u.observe(g);
    g.seats[2].bet = 180; u.observe(g);
    const auto& bets = u.actions();
    CHECK(bets.size() == 3, "scenario2: three actions");
    CHECK(bets.size() == 3 && bets[0] == A(2, 0, ActKind::kRaise, 60), "open raise to 60");
    CHECK(bets.size() == 3 && bets[1] == A(0, 0, ActKind::kRaise, 180), "3-bet to 180");
    CHECK(bets.size() == 3 && bets[2] == A(2, 0, ActKind::kCall, 180), "call the 3-bet");
  }

  std::printf("handtrackertest: streets, check-around, sparse frames\n");
  {
    // Multi-street hand (heads-up after seat1 folds preflop): a bet on every
    // street carries the right street index (0..3).
    HandTracker t;
    TableState s = pf_base({"Ah", "Kd"});
    t.observe(s);
    s.seats[2].bet = 60;        t.observe(s);  // raise preflop
    s.seats[1].in_hand = false; t.observe(s);  // seat1 folds
    s.seats[0].bet = 60;        t.observe(s);  // call -> heads-up (0,2)
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[2].bet = 0; t.observe(s);  // flop
    s.seats[2].bet = 40;  t.observe(s);        // flop bet
    s.seats[0].bet = 40;  t.observe(s);        // flop call
    s.board.push_back("Ks"); s.seats[0].bet = 0; s.seats[2].bet = 0; t.observe(s);       // turn
    s.seats[2].bet = 100; t.observe(s);        // turn bet
    s.seats[0].bet = 100; t.observe(s);        // turn call
    s.board.push_back("3c"); s.seats[0].bet = 0; s.seats[2].bet = 0; t.observe(s);       // river
    s.seats[2].bet = 200; t.observe(s);        // river bet
    s.seats[0].bet = 200; t.observe(s);        // river call
    const auto& acts = t.actions();
    CHECK(has(acts, A(2, 1, ActKind::kBet, 40)), "seat2 bets 40 on the flop");
    CHECK(has(acts, A(0, 1, ActKind::kCall, 40)), "hero calls 40 on the flop");
    CHECK(has(acts, A(2, 2, ActKind::kBet, 100)), "seat2 bets 100 on the turn (street 2)");
    CHECK(has(acts, A(2, 3, ActKind::kBet, 200)), "seat2 bets 200 on the river (street 3)");
  }
  {
    // Check-around flop: heads-up (0,2) both check the flop; the turn card
    // reveals the flop as a check-around -> two checks at street 1.
    HandTracker c;
    TableState s = pf_base({"Td", "Tc"});
    c.observe(s);
    s.seats[2].bet = 60;        c.observe(s);
    s.seats[1].in_hand = false; c.observe(s);
    s.seats[0].bet = 60;        c.observe(s);  // heads-up (0,2)
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[2].bet = 0; c.observe(s);  // flop, both 0
    s.board.push_back("Ks");    c.observe(s);  // turn -> flop was a check-around
    const auto& acts = c.actions();
    CHECK(has(acts, A(0, 1, ActKind::kCheck, {})), "hero checks flop");
    CHECK(has(acts, A(2, 1, ActKind::kCheck, {})), "villain checks flop");
  }
  {
    // Sparse poll: all three limp to the flop, hero bets, then both opponents
    // fold in one frame -> two folds, ordered clockwise (seat1 before seat2).
    HandTracker m;
    TableState s = pf_base({"Ad", "Ac"});
    m.observe(s);
    s.seats[2].bet = 20; m.observe(s);  // button limps
    s.seats[1].bet = 20; m.observe(s);  // SB completes
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[1].bet = 0; s.seats[2].bet = 0; m.observe(s);  // flop, all 3 in
    s.seats[0].bet = 30; m.observe(s);  // hero bets
    s.seats[1].in_hand = false; s.seats[2].in_hand = false; m.observe(s);  // both fold, one frame
    const auto& acts = m.actions();
    CHECK(has(acts, A(1, 1, ActKind::kFold, {})), "seat1 folds the flop");
    CHECK(has(acts, A(2, 1, ActKind::kFold, {})), "seat2 folds the flop");
    CHECK(fold_order(acts, 1) < fold_order(acts, 2), "sparse folds ordered by position");
  }

  std::printf("handtrackertest: degrade (mid-hand join + unread)\n");
  {
    // First frame is mid-hand (flop already out): start no hand, emit nothing.
    HandTracker t;
    TableState flop = pf_base({"Ah", "Kd"});
    flop.board = {"2h", "7s", "Jd"};  // joined on the flop
    t.observe(flop);
    CHECK(t.hand_id() == 0, "joined mid-hand -> no hand started");
    CHECK(t.actions().empty(), "joined mid-hand -> no fabricated actions");
    t.observe(pf_base({"Ah", "Kd"}));  // a clean new deal afterwards
    CHECK(t.hand_id() == 1, "recovers on the next clean deal");
  }
  {
    // Board empty but a seat has already opened above the BB -> preflop action
    // has started, so this is NOT a clean start.
    HandTracker u;
    TableState raised = pf_base({"Qh", "Qs"});
    raised.seats[2].bet = 60;  // button already opened to 60 (> BB 20)
    u.observe(raised);
    CHECK(u.hand_id() == 0, "pre-action already present -> no clean start");
  }
  {
    // Unread bet: seat2's bet did not OCR -> no start_stack and no action for it.
    HandTracker v;
    TableState s = pf_base({"Jc", "Jd"});
    s.seats[2].bet = std::nullopt;  // button's bet unread
    v.observe(s);                   // still a clean start (others <= BB)
    s.seats[1].in_hand = false; v.observe(s);  // SB folds; seat2 stays in, unread
    CHECK(v.hand_id() == 1, "unread-bet seat still allows a clean start");
    CHECK(!v.start_stacks()[2].has_value(), "unread seat has no start_stack");
    CHECK(count_for_seat(v.actions(), 2) == 0, "unread seat gets no action");
  }

  std::printf("handtrackertest: review fixes\n");
  {
    // F2: a limped pot whose blinds didn't OCR (street_max stays 0) must NOT be
    // reported as a preflop check-around when the flop appears -- blinds are
    // forced, so preflop is never a check-around.
    HandTracker t;
    TableState s = pf_base({"9h", "9d"});
    s.seats[0].bet = std::nullopt;  // blinds unread this frame
    s.seats[1].bet = std::nullopt;
    s.seats[2].bet = std::nullopt;
    t.observe(s);                   // clean start (no readable bet > BB)
    s.board = {"2h", "7s", "Jd"};   // flop
    t.observe(s);
    int preflop_checks = 0;
    for (const BettingAction& a : t.actions()) {
      if (a.street == 0 && a.kind == ActKind::kCheck) ++preflop_checks;
    }
    CHECK(preflop_checks == 0, "no fabricated preflop check-around");
  }
  {
    // F3: two hands in a row with identical hero hole cards -- the board
    // resetting to empty still starts a new hand (pot-reset secondary signal).
    HandTracker h;
    TableState s = pf_base({"Ah", "Kd"});
    h.observe(s);                                 // hand 1
    s.seats[2].bet = 60;        h.observe(s);
    s.seats[1].in_hand = false; h.observe(s);
    s.seats[0].bet = 60;        h.observe(s);
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[2].bet = 0; h.observe(s);  // flop
    CHECK(h.hand_id() == 1, "hand 1 in progress through the flop");
    h.observe(pf_base({"Ah", "Kd"}));             // new deal, SAME hero cards
    CHECK(h.hand_id() == 2, "duplicate hole cards -> still a new hand (board reset)");
    CHECK(h.actions().empty(), "new hand cleared the prior hand's log");
  }
  {
    // F1: a sparse poll catching two bet changes in one frame. After the button
    // opens, the SB (seat0, first to act) 3-bets and the BB (seat1) cold-calls;
    // the raise must land on the SB and the call on the BB (clockwise order).
    HandTracker w;
    TableState s = pf_base({"Kh", "Ks"});
    w.observe(s);
    s.seats[2].bet = 60; w.observe(s);                         // button opens to 60
    s.seats[0].bet = 180; s.seats[1].bet = 180; w.observe(s);  // SB 3-bets, BB cold-calls (one frame)
    const auto& acts = w.actions();
    CHECK(has(acts, A(0, 0, ActKind::kRaise, 180)), "SB (first to act) gets the 3-bet raise");
    CHECK(has(acts, A(1, 0, ActKind::kCall, 180)), "BB gets the cold-call");
  }

  std::printf("handtrackertest: JSON serialization (increment 2)\n");
  {
    // A preflop raise/fold/call serializes to the expected action array:
    // 1-based seats (matching to_json), string kinds, int street, optional to.
    HandTracker t;
    TableState f = pf_base({"Ah", "Kd"});
    t.observe(f);
    f.seats[2].bet = 60;        t.observe(f);
    f.seats[1].in_hand = false; t.observe(f);
    f.seats[0].bet = 60;        t.observe(f);
    nlohmann::json acts = actions_to_json(t.actions());
    CHECK(acts.is_array() && acts.size() == 3, "json: three actions");
    CHECK(acts.size() == 3 && acts[0]["seat"] == 3 && acts[0]["kind"] == "raise" &&
              acts[0]["street"] == 0 && acts[0]["to"] == 60,
          "json: action0 = seat3 raise to 60 preflop");
    CHECK(acts.size() == 3 && acts[1]["seat"] == 2 && acts[1]["kind"] == "fold" &&
              !acts[1].contains("to"),
          "json: action1 = seat2 fold, no 'to'");
    CHECK(acts.size() == 3 && acts[2]["seat"] == 1 && acts[2]["kind"] == "call" &&
              acts[2]["to"] == 60,
          "json: action2 = seat1 call to 60");

    // attach_hand_log merges the log + pre-blind stacks into a serialized state.
    nlohmann::json state = to_json(f);
    attach_hand_log(state, t);
    CHECK(state.contains("actions") && state["actions"].size() == 3, "attach: actions present");
    bool hero_ss = false;
    for (const nlohmann::json& sj : state["seats"]) {
      if (sj["index"] == 1) hero_ss = sj.contains("start_stack") && sj["start_stack"] == 300.0;
    }
    CHECK(hero_ss, "attach: hero (seat1) start_stack = 300");

    // The hand id travels in the JSON: Kestrel's structured codec delimits and
    // counts hands by a changing hand id (connector `hand:`), so a missing or
    // static id leaves it unable to close a hand (hands:0).
    CHECK(state.contains("hand_id") && state["hand_id"] == t.hand_id() && t.hand_id() >= 1,
          "attach: hand_id present and matches the tracker");
    HandTracker none;
    nlohmann::json no_hand = to_json(pf_base({"Ah", "Kd"}));
    attach_hand_log(no_hand, none);
    CHECK(no_hand.value("hand_id", -1) == 0 && no_hand["actions"].empty(),
          "attach: no tracked hand -> hand_id 0, empty actions");
  }

  std::printf("handtrackertest: new-hand guard (review I2)\n");
  {
    // I2: a transient empty board mid-hand (a one-frame community-card misread)
    // must NOT be read as a fresh deal. A real deal has only the blinds in the
    // pot; a mid-hand frame's pot is far larger. Same hero cards (secondary,
    // board-reset path), current street bets 0 (so the over-BB guard can't help).
    HandTracker t;
    TableState s = pf_base({"Ah", "Kd"});
    s.total_pot = 30;            // deal: sb10 + bb20
    t.observe(s);                // hand 1
    s.seats[2].bet = 60;        t.observe(s);
    s.seats[1].in_hand = false; t.observe(s);
    s.seats[0].bet = 60;        t.observe(s);
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[2].bet = 0; s.total_pot = 150; t.observe(s);
    CHECK(t.hand_id() == 1, "I2: hand 1 through the flop");
    const std::size_t log_len = t.actions().size();
    TableState misread = s;
    misread.board.clear();        // community cards failed to recognize this frame
    misread.seats[0].bet = 0; misread.seats[2].bet = 0;  // between streets, no current bets
    misread.total_pot = 150;      // pot still reflects the live hand
    t.observe(misread);
    CHECK(t.hand_id() == 1, "I2: empty board with a big pot is NOT a new deal");
    CHECK(t.actions().size() == log_len, "I2: the action log is preserved (not wiped)");
  }
  {
    // I2 complement: a genuine new deal (pot back to the blinds) still anchors a
    // new hand even when the hero's hole cards repeat -- the guard is not so
    // broad that it suppresses real deals.
    HandTracker t;
    TableState s = pf_base({"Ah", "Kd"});
    s.total_pot = 30;
    t.observe(s);                                   // hand 1
    s.seats[2].bet = 60; t.observe(s);
    s.board = {"2h", "7s", "Jd"}; s.seats[0].bet = 0; s.seats[2].bet = 0; s.total_pot = 90; t.observe(s);
    CHECK(t.hand_id() == 1, "I2: hand 1 reaches the flop");
    TableState deal2 = pf_base({"Ah", "Kd"});       // new deal, SAME hero cards
    deal2.total_pot = 30;                           // pot back to the blinds
    t.observe(deal2);
    CHECK(t.hand_id() == 2, "I2: real new deal (pot ~ blinds) still anchors despite duplicate cards");
  }

  if (failures == 0) {
    std::printf("handtrackertest: ALL PASS\n");
  } else {
    std::printf("handtrackertest: %d FAILURE(S)\n", failures);
  }
  return failures == 0 ? 0 : 1;
}
