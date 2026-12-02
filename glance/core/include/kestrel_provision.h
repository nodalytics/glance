#pragma once

#include <functional>
#include <string>

#include "watch.h"

namespace glance {

// Provision a Kestrel session from table open/close events (glance watch).
//
// glance watches the human drive the lobby; the moment a playable table opens it
// starts a Kestrel session against a named connector (so Kestrel plays the
// table), and when the table closes it stops that session. The transport is
// injected (Starter/Stopper) so this tests without a network, exactly like
// TableWatcher abstracts its Grabber/Sleeper.
//
//   kOpened  (no active session) -> start_(connector) -> hold the session id
//   kUpdated                     -> nothing (the session plays on)
//   kClosed  (active session)    -> stop_(id) -> clear the session id
//
// A start that returns an empty id (failure) leaves no active session, so a
// later close stops nothing; a second open while active does not double-start.
class KestrelProvisioner {
 public:
  // Start a session for `connector`; return its id, or "" on failure.
  using Starter = std::function<std::string(const std::string& connector)>;
  // Stop the session with this id.
  using Stopper = std::function<void(const std::string& session_id)>;

  KestrelProvisioner(std::string connector, Starter start, Stopper stop);

  // Feed each watch event; see the class comment for the transitions.
  void on_event(const WatchEvent& event);

  // The active session id, or "" when none.
  const std::string& session_id() const { return session_id_; }

 private:
  std::string connector_;
  Starter start_;
  Stopper stop_;
  std::string session_id_;
};

}  // namespace glance
