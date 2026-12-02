#include "kestrel_provision.h"

#include <utility>

namespace glance {

KestrelProvisioner::KestrelProvisioner(std::string connector, Starter start, Stopper stop)
    : connector_(std::move(connector)), start_(std::move(start)), stop_(std::move(stop)) {}

void KestrelProvisioner::on_event(const WatchEvent& event) {
  switch (event.kind) {
    case WatchEvent::Kind::kOpened:
      // Start a session only when none is active (a re-open while playing is a
      // no-op). A start that returns "" (failure) leaves no active session.
      if (session_id_.empty() && start_) session_id_ = start_(connector_);
      break;
    case WatchEvent::Kind::kUpdated:
      // The table advanced; the session plays on. Nothing to do.
      break;
    case WatchEvent::Kind::kClosed:
      if (!session_id_.empty()) {
        if (stop_) stop_(session_id_);
        session_id_.clear();
      }
      break;
  }
}

}  // namespace glance
