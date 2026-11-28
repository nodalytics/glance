#include "verify.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace glance {

namespace {

// A single changed field: its key (for expectation matching) and a
// human-readable description (for the trace / VerifyResult).
struct FieldChange {
  std::string key;
  std::string desc;
};

constexpr double kAmountEps = 0.5;  // ignore sub-chip OCR wobble

std::string fmt_num(const std::optional<double>& v) {
  if (!v) return "-";
  char b[32];
  std::snprintf(b, sizeof(b), "%g", *v);
  return b;
}

std::string fmt_stack(double s) { return s < 0.0 ? std::string("-") : fmt_num(s); }

std::string fmt_bool(bool b) { return b ? "true" : "false"; }

std::string join(const std::vector<std::string>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i) s += " ";
    s += v[i];
  }
  return s + "]";
}

std::string fmt_opt_str(const std::optional<std::string>& v) { return v ? *v : std::string("-"); }

bool num_changed(const std::optional<double>& a, const std::optional<double>& b) {
  if (a.has_value() != b.has_value()) return true;
  if (!a) return false;
  return std::fabs(*a - *b) > kAmountEps;
}

bool stack_changed(double a, double b) {
  if ((a < 0.0) != (b < 0.0)) return true;
  if (a < 0.0) return false;
  return std::fabs(a - b) > kAmountEps;
}

// PreFlop < Flop < Turn < River; -1 for unknown/unset.
int stage_ord(const std::optional<std::string>& s) {
  if (!s) return -1;
  if (*s == "PreFlop") return 0;
  if (*s == "Flop") return 1;
  if (*s == "Turn") return 2;
  if (*s == "River") return 3;
  return -1;
}

void add(std::vector<FieldChange>& out, const std::string& key, const std::string& before,
         const std::string& after) {
  out.push_back({key, key + ": " + before + " -> " + after});
}

std::vector<FieldChange> collect_changes(const TableState& a, const TableState& b) {
  std::vector<FieldChange> ch;

  if (num_changed(a.total_pot, b.total_pot)) add(ch, "pot", fmt_num(a.total_pot), fmt_num(b.total_pot));
  if (num_changed(a.call_value, b.call_value))
    add(ch, "call", fmt_num(a.call_value), fmt_num(b.call_value));
  if (num_changed(a.raise_value, b.raise_value))
    add(ch, "raise", fmt_num(a.raise_value), fmt_num(b.raise_value));
  if (a.my_turn != b.my_turn) add(ch, "my_turn", fmt_bool(a.my_turn), fmt_bool(b.my_turn));
  if (a.game_stage != b.game_stage)
    add(ch, "stage", fmt_opt_str(a.game_stage), fmt_opt_str(b.game_stage));
  if (a.board != b.board) add(ch, "board", join(a.board), join(b.board));
  if (a.dealer_position != b.dealer_position)
    add(ch, "dealer", a.dealer_position ? std::to_string(*a.dealer_position) : "-",
        b.dealer_position ? std::to_string(*b.dealer_position) : "-");

  // Seats, matched by index (p1 = seat 0 in the field grammar).
  std::map<int, const Seat*> am, bm;
  for (const auto& s : a.seats) am[s.index] = &s;
  for (const auto& s : b.seats) bm[s.index] = &s;
  std::map<int, bool> indices;
  for (const auto& kv : am) indices[kv.first] = true;
  for (const auto& kv : bm) indices[kv.first] = true;
  for (const auto& kv : indices) {
    const int i = kv.first;
    const std::string p = "p" + std::to_string(i + 1);
    const Seat* sa = am.count(i) ? am[i] : nullptr;
    const Seat* sb = bm.count(i) ? bm[i] : nullptr;
    const double stack_a = sa ? sa->stack : -1.0;
    const double stack_b = sb ? sb->stack : -1.0;
    if (stack_changed(stack_a, stack_b)) add(ch, p, fmt_stack(stack_a), fmt_stack(stack_b));
    const std::optional<double> bet_a = sa ? sa->bet : std::nullopt;
    const std::optional<double> bet_b = sb ? sb->bet : std::nullopt;
    if (num_changed(bet_a, bet_b)) add(ch, p + "_bet", fmt_num(bet_a), fmt_num(bet_b));
    const std::optional<std::string> name_a = sa ? sa->name : std::nullopt;
    const std::optional<std::string> name_b = sb ? sb->name : std::nullopt;
    if (name_a != name_b) add(ch, p + "_name", fmt_opt_str(name_a), fmt_opt_str(name_b));
    const std::vector<std::string> cards_a = sa ? sa->cards : std::vector<std::string>{};
    const std::vector<std::string> cards_b = sb ? sb->cards : std::vector<std::string>{};
    if (cards_a != cards_b) add(ch, p + "_cards", join(cards_a), join(cards_b));
    const bool in_a = sa ? sa->in_hand : false;
    const bool in_b = sb ? sb->in_hand : false;
    if (in_a != in_b) add(ch, p + "_in_hand", fmt_bool(in_a), fmt_bool(in_b));
  }
  return ch;
}

}  // namespace

std::vector<std::string> diff_states(const TableState& before, const TableState& after) {
  std::vector<std::string> out;
  for (const auto& c : collect_changes(before, after)) out.push_back(c.desc);
  return out;
}

VerifyResult verify_after_act(const TableState& before, const TableState& after,
                              const ActExpectation& expect) {
  const std::vector<FieldChange> ch = collect_changes(before, after);
  VerifyResult r;
  for (const auto& c : ch) r.changes.push_back(c.desc);

  switch (expect.kind) {
    case ActExpectation::Kind::kChanged:
      r.satisfied = !ch.empty();
      r.reason = r.satisfied ? "state changed" : "state unchanged after the action";
      break;
    case ActExpectation::Kind::kMyTurnEnded:
      r.satisfied = before.my_turn && !after.my_turn;
      r.reason = r.satisfied ? "my_turn ended (true -> false)"
                 : before.my_turn ? "still my turn after the action"
                                  : "was not my turn to begin with";
      break;
    case ActExpectation::Kind::kFieldChanged: {
      bool hit = false;
      for (const auto& c : ch)
        if (c.key == expect.field) hit = true;
      r.satisfied = hit;
      r.reason = hit ? ("field '" + expect.field + "' changed")
                     : ("field '" + expect.field + "' did not change");
      break;
    }
    case ActExpectation::Kind::kStageAdvanced: {
      const int oa = stage_ord(before.game_stage), ob = stage_ord(after.game_stage);
      r.satisfied = oa >= 0 && ob > oa;
      r.reason = r.satisfied ? ("stage advanced (" + fmt_opt_str(before.game_stage) + " -> " +
                                fmt_opt_str(after.game_stage) + ")")
                             : "stage did not advance";
      break;
    }
  }
  return r;
}

}  // namespace glance
