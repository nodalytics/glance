#pragma once

#include <functional>

#include <nlohmann/json.hpp>

namespace glance {

// A watched table transition.
struct WatchEvent {
  enum class Kind { kOpened, kUpdated, kClosed };
  Kind kind;
  nlohmann::json state;  // parsed state for kOpened/kUpdated; null for kClosed
};

// Auto-detect tables: the human drives the app (lobby, buy-in, open a table);
// the moment a poker table is on screen glance locks on and continues. The
// watcher polls a Grabber (one grab + parse: is a table present, and if so its
// state) and emits Opened / Updated / Closed transitions. It is abstract over
// the Grabber and the Sleeper so it tests without a live screen, exactly like
// FlowRunner.
class TableWatcher {
 public:
  // One poll. Returns true when a table is present; on true, fills state_out
  // with the parsed state.
  using Grabber = std::function<bool(nlohmann::json& state_out)>;
  using Emit = std::function<void(const WatchEvent&)>;
  using Sleeper = std::function<void(int ms)>;

  TableWatcher(Grabber grab, Emit emit, Sleeper sleep = {});

  // Poll (immediately, then every poll_ms), emitting transitions:
  //   no table -> table      : kOpened  (with the state)
  //   table, state changed   : kUpdated (with the new state)
  //   table -> no table      : kClosed
  // Runs max_polls iterations, or until stop() when max_polls == 0.
  void run(int poll_ms, int max_polls = 0);
  void stop();

 private:
  Grabber grab_;
  Emit emit_;
  Sleeper sleep_;
  bool stop_ = false;
};

}  // namespace glance
