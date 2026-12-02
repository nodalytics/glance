#pragma once

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace glance {

// Translate a poker action (and an optional raise-TO amount) into the /sequence
// steps glance executes on the table. Pure logic: no display, no mapping — the
// caller (the control service / server) resolves each step's geometry and
// reports an unresolved target (e.g. a "bet_field" the mapping lacks).
//
//   fold / call / check / allin, or raise with no amount  -> [{"action": name}]
//   raise or bet WITH an amount                           -> set the bet box,
//       type the amount, then click the button:
//       [{"action":"bet_field"}, {"type":"<amount>"}, {"action": name}]
//
// `amount` is the raise-TO total in the table's own chip units (what glance OCRs
// and what the bet box takes). It is formatted minimally ("200", "37.5"). An
// amount on a non-sizing action (fold/call/check/allin) is ignored.
nlohmann::json act_steps(const std::string& action, std::optional<double> amount);

}  // namespace glance
