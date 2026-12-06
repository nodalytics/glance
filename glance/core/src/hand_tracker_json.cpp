// JSON serialization for the HandTracker action log (hand_tracker_json.h).

#include "hand_tracker_json.h"

#include <cstddef>

namespace glance {

static const char* kind_str(ActKind k) {
  switch (k) {
    case ActKind::kFold:  return "fold";
    case ActKind::kCheck: return "check";
    case ActKind::kCall:  return "call";
    case ActKind::kBet:   return "bet";
    case ActKind::kRaise: return "raise";
  }
  return "fold";
}

nlohmann::json actions_to_json(const std::vector<BettingAction>& actions) {
  nlohmann::json arr = nlohmann::json::array();
  for (const BettingAction& a : actions) {
    nlohmann::json o;
    o["seat"] = a.seat + 1;  // 1-based, matching to_json(TableState)
    o["street"] = a.street;
    o["kind"] = kind_str(a.kind);
    if (a.to.has_value()) o["to"] = *a.to;
    arr.push_back(o);
  }
  return arr;
}

void attach_hand_log(nlohmann::json& j, const HandTracker& tracker) {
  // The hand id delimits hands for a polling codec: Kestrel's structured codec
  // counts a hand only when this value changes, and does nothing while it is
  // empty. 0 means no clean-started hand is being tracked.
  j["hand_id"] = tracker.hand_id();
  j["actions"] = actions_to_json(tracker.actions());
  const std::vector<std::optional<double>>& ss = tracker.start_stacks();
  if (!j.contains("seats") || !j["seats"].is_array()) return;
  for (nlohmann::json& sj : j["seats"]) {
    if (!sj.contains("index")) continue;
    const int zero = sj["index"].get<int>() - 1;  // API seat is 1-based
    if (zero >= 0 && static_cast<std::size_t>(zero) < ss.size() &&
        ss[static_cast<std::size_t>(zero)].has_value()) {
      sj["start_stack"] = *ss[static_cast<std::size_t>(zero)];
    }
  }
}

}  // namespace glance
