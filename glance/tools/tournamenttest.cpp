// parse_tournament_hud: turn a table's OCR'd HUD region texts into tournament /
// MTT fields (blinds, ante, players-left, place, prize ladder). Pure logic — no
// OCR, no mapping, no display. Proves the glance->Kestrel field-state path: the
// numbers a 9-max model needs for push/fold, ICM and finish, read straight off
// an ACR tournament table's HUD (see research/test_images/img.jpeg).

#include <cstdio>
#include <map>
#include <string>

#include "tournament_hud.h"

static int failures = 0;
#define CHECK(cond, msg)                \
  do {                                  \
    if (cond) {                         \
      std::printf("  ok: %s\n", msg);   \
    } else {                            \
      std::printf("  FAIL: %s\n", msg); \
      ++failures;                       \
    }                                   \
    std::fflush(stdout);                \
  } while (0)

using glance::parse_tournament_hud;
using glance::TournamentHud;

static TournamentHud parse1(const std::string& key, const std::string& val) {
  return parse_tournament_hud({{key, val}});
}

int main() {
  // Blinds from the ACR table title bar (the real img.jpeg title string).
  {
    TournamentHud h = parse1(
        "blinds", "$0.11 - Lightning PKO - $5 GTD, Table 4 - No Limit - 2,500 / 5,000 Hold'em (36514215)");
    CHECK(h.small_blind && *h.small_blind == 2500.0, "blinds: SB 2,500 from title");
    CHECK(h.big_blind && *h.big_blind == 5000.0, "blinds: BB 5,000 from title");
    CHECK(!h.ante, "blinds: no ante when the title has none");
  }
  // Blinds + ante in one line.
  {
    TournamentHud h = parse1("blinds", "No Limit - 2,500 / 5,000, ante 625 Hold'em");
    CHECK(h.small_blind && *h.small_blind == 2500.0, "blinds+ante: SB 2,500");
    CHECK(h.big_blind && *h.big_blind == 5000.0, "blinds+ante: BB 5,000");
    CHECK(h.ante && *h.ante == 625.0, "blinds+ante: ante 625");
  }
  // Position: "<place> of <left>" with and without surrounding label text.
  {
    TournamentHud h = parse1("position", "13 of 20");
    CHECK(h.place && *h.place == 13, "position: place 13");
    CHECK(h.players_left && *h.players_left == 20, "position: players_left 20");
  }
  {
    TournamentHud h = parse1("position", "Your Position 13 of 20");
    CHECK(h.place && *h.place == 13, "position: place 13 past a label");
    CHECK(h.players_left && *h.players_left == 20, "position: players_left 20 past a label");
  }
  // First prize -> the top of the payout ladder.
  {
    TournamentHud h = parse1("first_prize", "$0.93");
    CHECK(h.payouts.size() == 1 && h.payouts[0] == 0.93, "first_prize: payouts = {0.93}");
  }
  {
    TournamentHud h = parse1("first_prize", "0.93");
    CHECK(h.payouts.size() == 1 && h.payouts[0] == 0.93, "first_prize: $-less amount still parses");
  }
  // Our own prize, when shown.
  {
    TournamentHud h = parse1("prize", "$1.50");
    CHECK(h.prize && *h.prize == 1.50, "prize: our prize 1.50");
  }
  // Standalone ante region overrides.
  {
    TournamentHud h = parse1("ante", "625");
    CHECK(h.ante && *h.ante == 625.0, "ante: standalone region");
  }
  // All the ACR HUD regions together (what the scraper will hand us).
  {
    TournamentHud h = parse_tournament_hud({
        {"blinds", "No Limit - 2,500 / 5,000 Hold'em"},
        {"position", "13 of 20"},
        {"first_prize", "$0.93"},
    });
    CHECK(h.small_blind && *h.small_blind == 2500.0, "combined: SB");
    CHECK(h.big_blind && *h.big_blind == 5000.0, "combined: BB");
    CHECK(h.place && *h.place == 13, "combined: place");
    CHECK(h.players_left && *h.players_left == 20, "combined: players_left");
    CHECK(h.payouts.size() == 1 && h.payouts[0] == 0.93, "combined: payouts");
  }
  // Garbage / empty leaves everything unset (no false reads cross to Kestrel).
  {
    TournamentHud h = parse_tournament_hud({{"position", "--"}, {"blinds", "Hold'em"}});
    CHECK(!h.place && !h.players_left, "garbage position: unset");
    CHECK(!h.small_blind && !h.big_blind, "no slash: blinds unset");
    CHECK(h.payouts.empty(), "no prize region: payouts empty");
  }
  {
    TournamentHud h = parse_tournament_hud({});
    CHECK(!h.small_blind && !h.place && h.payouts.empty(), "empty map: nothing set");
  }

  std::printf(failures ? "tournamenttest: FAIL (%d)\n" : "tournamenttest: PASS\n", failures);
  return failures ? 1 : 0;
}
