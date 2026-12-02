#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace glance {

// Tournament / MTT context parsed out of a table's HUD text. Every field is
// optional: only what the HUD actually showed is set. These map straight onto
// the matching TableState members (small_blind, big_blind, ante, players_left,
// place, payouts, prize) that the Kestrel structured connector reads.
struct TournamentHud {
  std::optional<double> small_blind;
  std::optional<double> big_blind;
  std::optional<double> ante;
  std::optional<int> players_left;
  std::optional<int> place;
  std::vector<double> payouts;   // prize ladder, best place first (as read)
  std::optional<double> prize;   // our own prize, when the HUD shows it
};

// Parse OCR'd HUD region texts into tournament fields. The map is keyed by the
// mapping's tournament-region names; recognized keys and what each yields:
//   "blinds"      a line/title containing "<sb> / <bb>" (and optionally
//                 "ante <n>") -> small_blind, big_blind, ante
//   "position"    "<place> of <left>" (any surrounding words ignored)
//                 -> place, players_left
//   "first_prize" a $amount -> payouts = { amount }
//   "prize"       a $amount -> prize (our own prize)
//   "ante"        a number  -> ante (overrides any ante found in "blinds")
// Amounts tolerate thousands separators and a leading '$'. Unparseable or
// missing fields are simply left unset. Pure logic: no OCR, no mapping.
TournamentHud parse_tournament_hud(const std::map<std::string, std::string>& fields);

}  // namespace glance
