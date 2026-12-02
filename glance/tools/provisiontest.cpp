// KestrelProvisioner: turn table open/close (watch events) into Kestrel session
// start/stop. Abstract over the transport (injected start/stop callables) so it
// tests without a network, like TableWatcher. Proves: open starts one session,
// updates do nothing, close stops it, a second open does not double-start, and a
// failed start leaves nothing to stop.

#include <cstdio>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "kestrel_provision.h"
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
  using glance::KestrelProvisioner;
  using glance::WatchEvent;

  auto opened = [] {
    return WatchEvent{WatchEvent::Kind::kOpened, {{"stage", "PreFlop"}}};
  };
  auto updated = [] {
    return WatchEvent{WatchEvent::Kind::kUpdated, {{"stage", "Flop"}}};
  };
  auto closed = [] { return WatchEvent{WatchEvent::Kind::kClosed, nullptr}; };

  // Normal lifecycle: open -> start once; update -> nothing; close -> stop once.
  {
    std::vector<std::string> started;
    std::vector<std::string> stopped;
    KestrelProvisioner p(
        "glance-table",
        [&](const std::string& connector) {
          started.push_back(connector);
          return std::string("sess-1");
        },
        [&](const std::string& id) { stopped.push_back(id); });

    p.on_event(opened());
    CHECK(started.size() == 1 && started[0] == "glance-table",
          "table OPENED starts one session for the connector");
    CHECK(p.session_id() == "sess-1", "the returned session id is held");

    p.on_event(updated());
    CHECK(started.size() == 1 && stopped.empty(), "UPDATED neither starts nor stops");

    p.on_event(closed());
    CHECK(stopped.size() == 1 && stopped[0] == "sess-1", "table CLOSED stops the session");
    CHECK(p.session_id().empty(), "session id is cleared after close");
  }

  // A second OPENED while a session is active does not double-start.
  {
    int starts = 0;
    KestrelProvisioner p(
        "glance-table",
        [&](const std::string&) {
          ++starts;
          return std::string("sess-A");
        },
        [&](const std::string&) {});
    p.on_event(opened());
    p.on_event(opened());
    CHECK(starts == 1, "a second OPENED while active does not start again");
  }

  // A failed start (empty id) leaves no active session, so a later CLOSED is a no-op.
  {
    int stops = 0;
    KestrelProvisioner p(
        "glance-table", [&](const std::string&) { return std::string(); },
        [&](const std::string&) { ++stops; });
    p.on_event(opened());
    CHECK(p.session_id().empty(), "a failed start holds no session id");
    p.on_event(closed());
    CHECK(stops == 0, "CLOSED after a failed start stops nothing");
  }

  // CLOSED with no session ever opened is a no-op.
  {
    int stops = 0;
    KestrelProvisioner p(
        "glance-table", [&](const std::string&) { return std::string("x"); },
        [&](const std::string&) { ++stops; });
    p.on_event(closed());
    CHECK(stops == 0, "CLOSED with no active session stops nothing");
  }

  std::printf(failures ? "provisiontest: FAIL (%d)\n" : "provisiontest: PASS\n", failures);
  return failures ? 1 : 0;
}
