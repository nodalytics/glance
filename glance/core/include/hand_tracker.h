#pragma once

#include <optional>
#include <string>
#include <vector>

#include "scraper.h"  // glance::TableState, glance::Seat

namespace glance {

// A single inferred betting action in a hand's action log. Blinds/antes are
// NOT actions here -- Kestrel's codec posts them from sb/bb/ante + the button.
enum class ActKind { kFold, kCheck, kCall, kBet, kRaise };

struct BettingAction {
  int seat = 0;              // seat index (0 == hero)
  int street = 0;            // 0=preflop, 1=flop, 2=turn, 3=river
  ActKind kind = ActKind::kFold;
  std::optional<double> to;  // street total the actor is now in for; unset if unread
};

// HandTracker turns a sequence of per-frame TableStates into the betting action
// log + pre-blind stacks for the current hand. It is stateful across frames:
// feed it every successful scrape via observe(). It never fabricates -- when a
// hand cannot be inferred from a clean start, hand_id() stays 0 and actions()
// is empty (the design doc's anti-goal).
class HandTracker {
 public:
  // Consume one scraped frame, updating the current hand (and starting a new
  // one when a fresh deal is detected).
  void observe(const TableState& state);

  // Forget the current hand entirely (hand_id() returns to 0). A fresh deal is
  // detected automatically by observe(); this is for an explicit reset.
  void reset();

  // 0 until a hand has been tracked from a clean start; increments per new deal.
  int hand_id() const { return hand_id_; }

  // The current hand's inferred action log, in order.
  const std::vector<BettingAction>& actions() const { return actions_; }

  // Pre-blind stack per seat index (size == max_players for the tracked hand);
  // a seat whose stack or bet was unread is left unset.
  const std::vector<std::optional<double>>& start_stacks() const { return start_stacks_; }

 private:
  // A clean new deal: board empty and the hero's hole cards differ from the
  // hand currently tracked.
  bool is_new_hand(const TableState& state) const;
  // Reset per-hand state, bump the hand counter, and capture pre-blind stacks.
  void begin_hand(const TableState& state);

  int hand_id_ = 0;
  std::vector<std::string> hero_cards_;  // the tracked hand's hero hole cards
  std::vector<std::optional<double>> start_stacks_;
  std::vector<BettingAction> actions_;

  // Per-seat tracking carried across frames (indexed by seat index).
  std::vector<double> last_bet_;  // last-seen street bet for the seat
  std::vector<bool> in_hand_;     // whether the seat is still in the hand
  double street_max_ = 0.0;       // highest street bet seen on the current street
  int street_ = 0;                // current street: 0=preflop,1=flop,2=turn,3=river
};

}  // namespace glance
