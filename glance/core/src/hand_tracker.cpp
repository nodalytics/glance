// HandTracker implementation (core/hand_tracker.h): infer a hand's betting
// action log + pre-blind stacks from a sequence of scraped TableStates.

#include "hand_tracker.h"

namespace glance {

// The hero's hole cards: the seat whose index is 0 (the bot's own seat).
static std::vector<std::string> hero_cards_of(const TableState& s) {
  for (const auto& seat : s.seats) {
    if (seat.index == 0) return seat.cards;
  }
  return {};
}

bool HandTracker::is_new_hand(const TableState& s) const {
  if (!s.board.empty()) return false;  // a clean start has an empty board
  const std::vector<std::string> hero = hero_cards_of(s);
  if (hero.empty()) return false;      // no hero cards read -> can't anchor a deal
  return hero != hero_cards_;          // different hole cards => a new deal
}

void HandTracker::begin_hand(const TableState& s) {
  ++hand_id_;
  actions_.clear();
  hero_cards_ = hero_cards_of(s);
  start_stacks_.assign(static_cast<std::size_t>(s.max_players), std::nullopt);
  for (const Seat& seat : s.seats) {
    if (seat.index < 0 || seat.index >= s.max_players) continue;
    // Pre-blind stack = what's behind now plus what's already in front (the
    // blind). Capture only when both numbers were actually read.
    if (seat.in_hand && seat.stack >= 0.0 && seat.bet.has_value()) {
      start_stacks_[static_cast<std::size_t>(seat.index)] = seat.stack + *seat.bet;
    }
  }
}

void HandTracker::observe(const TableState& s) {
  if (is_new_hand(s)) {
    begin_hand(s);
    return;
  }
  // Same hand, or a frame we cannot anchor to a clean start: Task 1 attributes
  // no actions (per-frame attribution is added in later tasks).
}

void HandTracker::reset() {
  hand_id_ = 0;
  hero_cards_.clear();
  start_stacks_.clear();
  actions_.clear();
}

}  // namespace glance
