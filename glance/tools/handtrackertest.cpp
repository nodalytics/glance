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

// A clean 3-max preflop baseline: button=seat2 (no blind), SB=seat1 (10),
// BB=hero=seat0 (20). Nobody has acted yet; the blinds are the baseline bets.
static TableState pf_base(std::vector<std::string> hero_cards) {
  TableState s;
  s.max_players = 3;
  s.small_blind = 10;
  s.big_blind = 20;
  s.dealer_position = 2;
  s.seats = {
      mkseat(0, 280, 20, std::move(hero_cards)),  // BB / hero
      mkseat(1, 290, 10),                         // SB
      mkseat(2, 300, 0),                          // button
  };
  return s;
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

  if (failures == 0) {
    std::printf("handtrackertest: ALL PASS\n");
  } else {
    std::printf("handtrackertest: %d FAILURE(S)\n", failures);
  }
  return failures == 0 ? 0 : 1;
}
