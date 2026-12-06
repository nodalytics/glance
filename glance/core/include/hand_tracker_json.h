#pragma once

#include <nlohmann/json.hpp>

#include "hand_tracker.h"

namespace glance {

// Serialize a betting action log to JSON: an array of objects
//   {seat, street, kind, to?}
// where seat is 1-based (matching to_json(TableState)'s seat numbering), street
// is the integer street index (0=preflop..3=river), kind is one of
// "fold"/"check"/"call"/"bet"/"raise", and "to" (the street total the actor is
// in for) is present only when it was read.
nlohmann::json actions_to_json(const std::vector<BettingAction>& actions);

// Attach a HandTracker's cross-frame output to an already-serialized table
// state: set j["actions"] to the action log and add "start_stack" (pre-blind)
// to each seat object in j["seats"] for which the tracker has a value. No-op on
// a state without a "seats" array.
void attach_hand_log(nlohmann::json& j, const HandTracker& tracker);

}  // namespace glance
