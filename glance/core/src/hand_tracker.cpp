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
  const std::size_t n = static_cast<std::size_t>(s.max_players);
  start_stacks_.assign(n, std::nullopt);
  last_bet_.assign(n, 0.0);
  in_hand_.assign(n, false);
  street_max_ = 0.0;
  for (const Seat& seat : s.seats) {
    if (seat.index < 0 || seat.index >= s.max_players) continue;
    const std::size_t i = static_cast<std::size_t>(seat.index);
    in_hand_[i] = seat.in_hand;
    const double bet = seat.bet.value_or(0.0);
    last_bet_[i] = bet;
    if (bet > street_max_) street_max_ = bet;
    // Pre-blind stack = what's behind now plus what's already in front (the
    // blind). Capture only when both numbers were actually read.
    if (seat.in_hand && seat.stack >= 0.0 && seat.bet.has_value()) {
      start_stacks_[i] = seat.stack + *seat.bet;
    }
  }
}

void HandTracker::observe(const TableState& s) {
  if (is_new_hand(s)) {
    begin_hand(s);
    return;
  }
  if (hand_id_ == 0) return;  // no clean-started hand to attribute against

  // Attribute each seat's change since the last frame to one betting action.
  for (const Seat& seat : s.seats) {
    if (seat.index < 0 || seat.index >= s.max_players) continue;
    const std::size_t i = static_cast<std::size_t>(seat.index);

    // A seat that was in the hand and no longer is has folded.
    if (in_hand_[i] && !seat.in_hand) {
      actions_.push_back(BettingAction{seat.index, 0, ActKind::kFold, std::nullopt});
      in_hand_[i] = false;
      continue;
    }
    if (!seat.in_hand || !seat.bet.has_value()) continue;  // out, or unread bet

    const double cur = *seat.bet;
    if (cur > last_bet_[i]) {
      ActKind kind;
      if (cur > street_max_) {
        kind = (street_max_ <= 0.0) ? ActKind::kBet : ActKind::kRaise;
        street_max_ = cur;
      } else {
        kind = ActKind::kCall;  // matched the current bet (or a short all-in call)
      }
      actions_.push_back(BettingAction{seat.index, 0, kind, cur});
      last_bet_[i] = cur;
    }
  }
}

void HandTracker::reset() {
  hand_id_ = 0;
  hero_cards_.clear();
  start_stacks_.clear();
  actions_.clear();
}

}  // namespace glance
