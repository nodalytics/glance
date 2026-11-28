// Unit tests for verify-after-act (verify.h): the generic state diff and the
// act-expectation checks. Pure logic over synthetic TableStates — no display,
// no tesseract — so it runs on every host. Mirrors tools/slumbottest.cpp.

#include <cstdio>
#include <string>
#include <vector>

#include "verify.h"

using glance::ActExpectation;
using glance::diff_states;
using glance::Seat;
using glance::TableState;
using glance::verify_after_act;

static int failures = 0;
#define CHECK(cond, msg)                  \
  do {                                    \
    if (cond) {                           \
      std::printf("  ok: %s\n", msg);     \
    } else {                              \
      std::printf("  FAIL: %s\n", msg);   \
      ++failures;                         \
    }                                     \
    std::fflush(stdout);                  \
  } while (0)

static bool starts_with(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

// A representative flop state: my turn, two seats in the hand.
static TableState base() {
  TableState s;
  s.max_players = 6;
  s.my_turn = true;
  s.total_pot = 243.5;
  s.call_value = 100.0;
  s.game_stage = "Flop";
  s.board = {"7d", "Ks", "Qh"};
  Seat p1;
  p1.index = 0;
  p1.cards = {"Ah", "2c"};
  p1.stack = 1500.0;
  p1.in_hand = true;
  Seat p2;
  p2.index = 1;
  p2.stack = 980.0;
  p2.in_hand = true;
  p2.name = "Villain";
  s.seats = {p1, p2};
  return s;
}

int main() {
  using K = ActExpectation::Kind;

  std::printf("diff + kChanged:\n");
  {
    const TableState a = base(), b = base();
    CHECK(diff_states(a, b).empty(), "identical states diff to nothing");
    CHECK(!verify_after_act(a, b, {K::kChanged, ""}).satisfied, "kChanged unsatisfied when nothing changed");
  }
  {
    TableState a = base(), b = base();
    b.total_pot = 500.0;
    const auto d = diff_states(a, b);
    CHECK(d.size() == 1 && starts_with(d[0], "pot:"), "a pot change is the one diff, keyed 'pot'");
    CHECK(verify_after_act(a, b, {K::kChanged, ""}).satisfied, "kChanged satisfied on a pot change");
    CHECK(verify_after_act(a, b, {K::kFieldChanged, "pot"}).satisfied, "kFieldChanged pot satisfied");
    CHECK(!verify_after_act(a, b, {K::kFieldChanged, "call"}).satisfied,
          "kFieldChanged call unsatisfied (call did not change)");
  }

  std::printf("numeric tolerance:\n");
  {
    TableState a = base(), b = base();
    b.total_pot = 243.7;  // within the 0.5 tolerance
    CHECK(diff_states(a, b).empty(), "sub-tolerance OCR wobble is not a change");
  }

  std::printf("my_turn ended:\n");
  {
    TableState a = base(), b = base();
    b.my_turn = false;
    CHECK(verify_after_act(a, b, {K::kMyTurnEnded, ""}).satisfied, "true -> false satisfies kMyTurnEnded");
    CHECK(!verify_after_act(a, base(), {K::kMyTurnEnded, ""}).satisfied,
          "still my turn -> kMyTurnEnded unsatisfied");
    TableState a0 = base(), b0 = base();
    a0.my_turn = false;
    b0.my_turn = false;
    CHECK(!verify_after_act(a0, b0, {K::kMyTurnEnded, ""}).satisfied,
          "was not my turn -> kMyTurnEnded unsatisfied");
  }

  std::printf("stage advanced:\n");
  {
    TableState a = base(), b = base();
    b.game_stage = "Turn";
    b.board = {"7d", "Ks", "Qh", "2s"};
    CHECK(verify_after_act(a, b, {K::kStageAdvanced, ""}).satisfied, "Flop -> Turn advances");
    TableState c = base();
    c.game_stage = "PreFlop";
    c.board = {};
    CHECK(!verify_after_act(a, c, {K::kStageAdvanced, ""}).satisfied, "Flop -> PreFlop does not advance");
    CHECK(!verify_after_act(a, base(), {K::kStageAdvanced, ""}).satisfied, "same stage does not advance");
  }

  std::printf("seat diffs:\n");
  {
    TableState a = base(), b = base();
    b.seats[1].stack = 920.0;  // p2 called 60
    b.seats[1].bet = 60.0;
    b.seats[0].cards = {};  // hero cards cleared
    const auto d = diff_states(a, b);
    bool p2 = false, p2bet = false, p1cards = false;
    for (const auto& s : d) {
      if (starts_with(s, "p2:")) p2 = true;
      if (starts_with(s, "p2_bet:")) p2bet = true;
      if (starts_with(s, "p1_cards:")) p1cards = true;
    }
    CHECK(p2 && p2bet && p1cards, "p2 stack, p2_bet and p1_cards changes are listed");
    CHECK(verify_after_act(a, b, {K::kFieldChanged, "p2_bet"}).satisfied, "kFieldChanged p2_bet satisfied");
    CHECK(verify_after_act(a, b, {K::kChanged, ""}).changes.size() >= 3,
          "VerifyResult carries the full diff");
  }

  std::printf(failures ? "verifytest: FAIL (%d)\n" : "verifytest: PASS\n", failures);
  return failures ? 1 : 0;
}
