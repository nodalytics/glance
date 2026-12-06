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

// Street index from the number of community cards: 0-2 -> preflop, 3 -> flop,
// 4 -> turn, 5+ -> river.
static int street_of(const std::vector<std::string>& board) {
  const std::size_t n = board.size();
  if (n >= 5) return 3;
  if (n == 4) return 2;
  if (n == 3) return 1;
  return 0;
}

// The seat with the given index in this frame, or nullptr.
static const Seat* seat_by_index(const TableState& s, int index) {
  for (const Seat& seat : s.seats) {
    if (seat.index == index) return &seat;
  }
  return nullptr;
}

// Seat index first to act on a street, under the convention that increasing
// seat index is the direction of play: SB = button+1, BB = button+2, UTG =
// button+3 (preflop first actor); the SB acts first postflop. Falls back to
// seat 0 when the button is unread. NOTE: this direction is an ASSUMPTION about
// how the ACR mapping numbers seats around the table -- verify it against a
// real/replayed ACR table before relying on the multi-action-per-frame ordering
// it drives (increment 3). Single-action-per-frame attribution does not use it.
static int first_to_act(int street, const TableState& s) {
  if (!s.dealer_position.has_value() || s.max_players <= 0) return 0;
  const int n = s.max_players;
  const int button = ((*s.dealer_position % n) + n) % n;
  const int offset = (street == 0) ? 3 : 1;  // UTG preflop, SB postflop
  return (button + offset) % n;
}

bool HandTracker::is_new_hand(const TableState& s) const {
  if (!s.board.empty()) return false;  // a clean start has an empty board
  const std::vector<std::string> hero = hero_cards_of(s);
  if (hero.empty()) return false;      // no hero cards read -> can't anchor a deal
  // Primary signal: the hero's hole cards differ from the tracked hand.
  // Secondary signal: the board reset to empty after we had reached a later
  // street -- a fresh deal even when the two hole-card strings happen to repeat
  // (board only grows within a hand, so empty + past-preflop means a new deal).
  const bool primary = (hero != hero_cards_);
  const bool secondary = (hand_id_ != 0 && street_ >= 1);
  if (!primary && !secondary) return false;
  // A clean start also means no voluntary action yet: no seat has put in more
  // than the big blind. We'd otherwise join mid-hand and invent a history, so
  // (when the big blind was read) treat an over-the-BB bet as a mid-hand join.
  if (s.big_blind.has_value()) {
    for (const Seat& seat : s.seats) {
      if (seat.bet.has_value() && *seat.bet > *s.big_blind) return false;
    }
  }
  // Secondary (board-reset) guard: a genuine fresh deal has only the blinds and
  // antes in the pot. When the pot was read and clearly exceeds that, an empty
  // board is a transient community-card misread mid-hand, not a new deal -- and
  // starting a hand here would wipe the log and capture a fictitious pre-blind
  // baseline (the anti-goal). The primary signal (hole cards changed) is not
  // gated: changed hole cards are a new deal regardless of the pot.
  if (secondary && !primary && s.total_pot.has_value() && s.big_blind.has_value()) {
    const double forced =
        s.small_blind.value_or(0.0) + *s.big_blind + s.ante.value_or(0.0);
    if (*s.total_pot > forced + *s.big_blind) return false;  // beyond blinds -> not a fresh deal
  }
  return true;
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
  street_ = 0;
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

  const int n = s.max_players;

  // A community card appeared: close out the completed street, then reset the
  // per-street baselines before attributing this frame.
  const int new_street = street_of(s.board);
  if (new_street > street_) {
    // Nobody bet the completed street => every seat still in it checked (emit
    // clockwise from that street's first actor). Preflop is never a check-around
    // (the blinds are forced), so only a completed postflop street qualifies.
    if (street_ >= 1 && street_max_ <= 0.0) {
      const int first = first_to_act(street_, s);
      for (int k = 0; k < n; ++k) {
        const int idx = (first + k) % n;
        if (static_cast<std::size_t>(idx) < in_hand_.size() && in_hand_[static_cast<std::size_t>(idx)]) {
          actions_.push_back(BettingAction{idx, street_, ActKind::kCheck, std::nullopt});
        }
      }
    }
    for (double& b : last_bet_) b = 0.0;
    street_max_ = 0.0;
    street_ = new_street;
  }

  // Attribute this frame's changes, visiting seats clockwise from first-to-act
  // so several changes in one frame (a sparse poll) land in play order.
  const int first = first_to_act(street_, s);
  for (int k = 0; k < n; ++k) {
    const int idx = (first + k) % n;
    const Seat* seat = seat_by_index(s, idx);
    if (!seat || static_cast<std::size_t>(idx) >= in_hand_.size()) continue;
    const std::size_t i = static_cast<std::size_t>(idx);

    // A seat that was in the hand and no longer is has folded.
    if (in_hand_[i] && !seat->in_hand) {
      actions_.push_back(BettingAction{idx, street_, ActKind::kFold, std::nullopt});
      in_hand_[i] = false;
      continue;
    }
    if (!seat->in_hand || !seat->bet.has_value()) continue;  // out, or unread bet

    const double cur = *seat->bet;
    if (cur > last_bet_[i]) {
      ActKind kind;
      if (cur > street_max_) {
        kind = (street_max_ <= 0.0) ? ActKind::kBet : ActKind::kRaise;
        street_max_ = cur;
      } else {
        kind = ActKind::kCall;  // matched the current bet (or a short all-in call)
      }
      actions_.push_back(BettingAction{idx, street_, kind, cur});
      last_bet_[i] = cur;
    }
  }
}

void HandTracker::reset() {
  hand_id_ = 0;
  hero_cards_.clear();
  start_stacks_.clear();
  actions_.clear();
  last_bet_.clear();
  in_hand_.clear();
  street_max_ = 0.0;
  street_ = 0;
}

}  // namespace glance
