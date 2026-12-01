// Drives TableWatcher with a scripted grabber and asserts the emitted
// transitions (Opened / Updated / Closed), using an injected sleeper so it never
// blocks on a real wait. Pure logic; no display.

#include <cstdio>
#include <vector>

#include <nlohmann/json.hpp>

#include "watch.h"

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

int main() {
  using glance::TableWatcher;
  using glance::WatchEvent;
  using nlohmann::json;

  const json a = {{"board", {"Ah", "8s"}}, {"game_stage", "Flop"}};
  const json b = {{"board", {"Ah", "8s", "Jh"}}, {"game_stage", "Flop"}};

  // Poll sequence: no, no, A, A(same), B(changed), no, no.
  struct Poll {
    bool found;
    json state;
  };
  std::vector<Poll> script = {{false, {}}, {false, {}}, {true, a}, {true, a},
                              {true, b},    {false, {}}, {false, {}}};

  size_t idx = 0;
  auto grab = [&](json& out) -> bool {
    if (idx >= script.size()) return false;
    const Poll& p = script[idx++];
    if (p.found) out = p.state;
    return p.found;
  };
  std::vector<WatchEvent> events;
  auto emit = [&](const WatchEvent& e) { events.push_back(e); };
  int sleeps = 0;
  auto sleep = [&](int) { ++sleeps; };

  TableWatcher w(grab, emit, sleep);
  w.run(/*poll_ms=*/500, /*max_polls=*/static_cast<int>(script.size()));

  CHECK(events.size() == 3, "exactly three transitions (opened, updated, closed)");
  if (events.size() == 3) {
    CHECK(events[0].kind == WatchEvent::Kind::kOpened && events[0].state == a,
          "first: table OPENED with state A");
    CHECK(events[1].kind == WatchEvent::Kind::kUpdated && events[1].state == b,
          "second: UPDATED to state B (deduped the unchanged A poll)");
    CHECK(events[2].kind == WatchEvent::Kind::kClosed, "third: table CLOSED");
  }
  CHECK(sleeps > 0, "used the injected sleeper (never blocked on a real wait)");

  // A table already present on the very first poll opens immediately.
  {
    std::vector<Poll> s2 = {{true, a}};
    size_t j = 0;
    std::vector<WatchEvent> ev2;
    TableWatcher w2([&](json& out) -> bool { if (j<s2.size()){ if(s2[j].found) out=s2[j].state; return s2[j++].found;} return false; },
                    [&](const WatchEvent& e) { ev2.push_back(e); }, [](int) {});
    w2.run(100, 1);
    CHECK(ev2.size() == 1 && ev2[0].kind == WatchEvent::Kind::kOpened,
          "a table present on the first poll opens at once");
  }

  std::printf(failures ? "watchtest: FAIL (%d)\n" : "watchtest: PASS\n", failures);
  return failures ? 1 : 0;
}
