#include "act_steps.h"

#include <cmath>
#include <string>

namespace glance {

namespace {

// Minimal decimal form of a chip amount: integral values carry no fraction
// ("200"), others drop trailing zeros ("37.5"). The bet box reads what glance
// types, so this is the text entered on the table.
std::string format_amount(double v) {
  if (std::isfinite(v) && v == std::floor(v)) {
    return std::to_string(static_cast<long long>(v));
  }
  std::string s = std::to_string(v);  // e.g. "37.500000"
  const std::string::size_type last = s.find_last_not_of('0');
  if (last != std::string::npos) s.erase(last + 1);
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}

nlohmann::json action_step(const std::string& name) {
  nlohmann::json j;
  j["action"] = name;
  return j;
}

}  // namespace

nlohmann::json act_steps(const std::string& action, std::optional<double> amount) {
  nlohmann::json steps = nlohmann::json::array();

  // Only a raise/bet carries a size. fold/call/check/allin (and an unsized
  // raise) are a single click; an amount on any of them is ignored.
  const bool sized = amount.has_value() && (action == "raise" || action == "bet");
  if (sized) {
    steps.push_back(action_step("bet_field"));
    nlohmann::json t;
    t["type"] = format_amount(*amount);
    steps.push_back(t);
  }
  steps.push_back(action_step(action));
  return steps;
}

}  // namespace glance
