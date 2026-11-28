#pragma once

// Verify-after-act (#17): the north-star primitive that turns blind control into
// act → observe → confirm. After a client injects an action it re-grabs and
// re-scrapes the window; this compares the before/after TableStates and reports
// whether the action had the expected effect. It is pure — no capture, no
// tesseract, no display — and generic: it knows nothing about poker rules, only
// how to diff the parsed state and check a caller-supplied expectation. glance
// decides nothing; the client sets the expectation.

#include <string>
#include <vector>

#include "scraper.h"  // TableState, Seat

namespace glance {

// Human-readable, field-level differences between two parsed states (e.g.
// "pot: 243.5 -> 500", "my_turn: true -> false", "stage: Flop -> Turn",
// "p2 stack: 980 -> 920"). Empty when the states are equivalent. Numeric fields
// use a small tolerance so OCR wobble is not reported as a change.
std::vector<std::string> diff_states(const TableState& before, const TableState& after);

// What a caller expected its action to accomplish, over the parsed state.
struct ActExpectation {
  enum class Kind {
    kChanged,        // the state changed in any observable way (the act did something)
    kMyTurnEnded,    // my_turn went true -> false (control passed on after acting)
    kFieldChanged,   // a named `field` changed
    kStageAdvanced,  // the street advanced (PreFlop -> Flop -> Turn -> River)
  };
  Kind kind = Kind::kChanged;
  // For kFieldChanged: one of pot / call / raise / stage / board / my_turn /
  // dealer, or a per-seat key p<n> (stack) / p<n>_bet / p<n>_name / p<n>_cards /
  // p<n>_in_hand (p1 is the bot's seat, index 0).
  std::string field;
};

struct VerifyResult {
  bool satisfied = false;             // did the after-state meet the expectation?
  std::string reason;                 // why (human-readable)
  std::vector<std::string> changes;   // the full field-level diff (diff_states)
};

// Check the post-action state against the expectation, given the pre-action
// state. Never captures or blocks; a client does the re-grab and calls this.
VerifyResult verify_after_act(const TableState& before, const TableState& after,
                              const ActExpectation& expect);

}  // namespace glance
