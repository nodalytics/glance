#include "watch.h"

#include <utility>

// Auto-detect tables (glance watch): poll a grabber and emit table
// Opened/Updated/Closed transitions. Pure logic over the injected Grabber and
// Sleeper — a live screen is wired in by the CLI, a script by the test.

namespace glance {

TableWatcher::TableWatcher(Grabber grab, Emit emit, Sleeper sleep)
    : grab_(std::move(grab)), emit_(std::move(emit)), sleep_(std::move(sleep)) {}

void TableWatcher::run(int poll_ms, int max_polls) {
  stop_ = false;
  bool prev_found = false;
  nlohmann::json last_state;
  for (int i = 0; (max_polls == 0 || i < max_polls) && !stop_; ++i) {
    if (i > 0 && sleep_) sleep_(poll_ms);  // poll immediately, then wait between polls

    nlohmann::json state;
    const bool found = grab_(state);

    if (found && !prev_found) {
      if (emit_) emit_({WatchEvent::Kind::kOpened, state});
      last_state = std::move(state);
    } else if (found && prev_found) {
      if (state != last_state) {  // dedupe: only report real changes
        if (emit_) emit_({WatchEvent::Kind::kUpdated, state});
        last_state = std::move(state);
      }
    } else if (!found && prev_found) {
      if (emit_) emit_({WatchEvent::Kind::kClosed, nlohmann::json()});
      last_state = nlohmann::json();
    }
    prev_found = found;
  }
}

void TableWatcher::stop() { stop_ = true; }

}  // namespace glance
