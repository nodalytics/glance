// TableState -> to_json: the fields Kestrel's structured connector reads,
// including the tournament / MTT context (sb, bb, ante, payouts, place, prize,
// finished, players_left). Pure serialization; no display. Also pins the
// 2 -> MTT requirement: a 2-handed and a 9-handed state both serialize their
// seats, and the tournament fields are omitted when unset.

#include <cstdio>

#include <nlohmann/json.hpp>

#include "scraper.h"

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

static glance::TableState seated(int n) {
  glance::TableState st;
  st.max_players = n;
  for (int i = 0; i < n; ++i) {
    glance::Seat s;
    s.index = i;
    s.stack = 1000.0 + i;
    s.in_hand = true;
    st.seats.push_back(s);
  }
  return st;
}

int main() {
  using nlohmann::json;

  // Seat-count agnostic: heads-up and a full 9-max table both serialize.
  {
    const json j2 = glance::to_json(seated(2));
    CHECK(j2["seats"].is_array() && j2["seats"].size() == 2 && j2["max_players"] == 2,
          "heads-up (2 seats) serializes its seats");
    const json j9 = glance::to_json(seated(9));
    CHECK(j9["seats"].is_array() && j9["seats"].size() == 9 && j9["max_players"] == 9,
          "a 9-max table (MTT) serializes its seats");
  }

  // Tournament / MTT fields are omitted when unset.
  {
    const json j = glance::to_json(seated(6));
    CHECK(!j.contains("sb") && !j.contains("bb") && !j.contains("ante"),
          "blinds/ante omitted when unread");
    CHECK(!j.contains("payouts") && !j.contains("place") && !j.contains("prize") &&
              !j.contains("finished") && !j.contains("players_left"),
          "payouts/place/prize/finished/players_left omitted when unread");
  }

  // Tournament / MTT fields are emitted when the scraper has them.
  {
    glance::TableState st = seated(9);
    st.small_blind = 50.0;
    st.big_blind = 100.0;
    st.ante = 12.5;
    st.players_left = 137;
    st.payouts = {1000.0, 600.0, 400.0};
    st.finished = true;
    st.place = 4;
    st.prize = 250.0;
    const json j = glance::to_json(st);
    CHECK(j.value("sb", 0.0) == 50.0 && j.value("bb", 0.0) == 100.0 && j.value("ante", 0.0) == 12.5,
          "blinds + ante serialize (sb/bb/ante)");
    CHECK(j.value("players_left", 0) == 137, "players_left serializes (MTT field size)");
    CHECK(j.contains("payouts") && j["payouts"].is_array() && j["payouts"].size() == 3 &&
              j["payouts"][0] == 1000.0,
          "payout ladder serializes, first place first");
    CHECK(j.value("finished", false) == true && j.value("place", 0) == 4 &&
              j.value("prize", 0.0) == 250.0,
          "finished/place/prize serialize");
  }

  std::printf(failures ? "statetest: FAIL (%d)\n" : "statetest: PASS\n", failures);
  return failures ? 1 : 0;
}
