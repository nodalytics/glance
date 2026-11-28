#pragma once

// North-star trace logger (roadmap M5): a deterministic, replayable record of
// each operate-an-app cycle — grab -> parsed state -> action taken -> (later,
// #17) post-action grab/state. It is pure observability scaffolding: glance
// decides nothing, so the log never holds a decision, only what glance SAW
// (a grab, a parsed state) and DID (an injected action). No per-app knowledge.
//
// Each record is one line of JSON (JSONL — one object per line), carrying a
// monotonic timestamp, a cycle id, an event kind, and a free-form JSON payload
// (the state via to_json(TableState), the action name/coords/backend, ...):
//
//   {"ts_us":123,"cycle":0,"event":"grab","payload":{...}}
//   {"ts_us":456,"cycle":0,"event":"state","payload":{...}}
//   {"ts_us":789,"cycle":0,"event":"action","payload":{"action":"call",...}}
//
// Records are appended to a file or a borrowed std::ostream (JSONL) and/or kept
// in a bounded in-memory ring buffer a server can expose. The class is
// thread-safe for concurrent appends (one mutex; httplib runs handlers on a
// pool). It is dependency-free beyond nlohmann/json, which glance already has.
//
// The logger is OPTIONAL everywhere it is wired: a null TraceLogger* is a
// single pointer compare on the hot path and costs nothing (see
// control_service.h).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace glance {

class TraceLogger {
 public:
  // The operate loop's event vocabulary. App-independent (the north star):
  // grab a frame, parse it to state, inject an action, re-grab/re-parse to
  // verify (post_state; the verify-after-act step is #17 — the logger supports
  // the kind, glance does not yet produce it).
  enum class Event { Grab, State, Action, PostState };
  static const char* event_name(Event e);  // "grab"/"state"/"action"/"post_state"

  struct Record {
    std::int64_t ts_us = 0;      // monotonic microseconds since the logger opened
    std::uint64_t cycle = 0;     // operate-cycle id (see begin_cycle)
    Event event = Event::Grab;
    nlohmann::json payload;      // to_json(TableState), action detail, grab info, ...
    nlohmann::json to_json() const;  // the full one-line record object
  };

  // In-memory only: records are kept in the ring buffer, nothing is written out.
  explicit TraceLogger(std::size_t ring_capacity = 256);
  // Append JSONL to a file (created/opened for append). good() reports whether
  // the file opened; records still populate the ring buffer even if it did not.
  explicit TraceLogger(const std::string& path, std::size_t ring_capacity = 256);
  // Append JSONL to a borrowed stream (NOT owned; it must outlive the logger).
  explicit TraceLogger(std::ostream& out, std::size_t ring_capacity = 256);

  TraceLogger(const TraceLogger&) = delete;
  TraceLogger& operator=(const TraceLogger&) = delete;

  // Open a new operate cycle and return its id (0 for the first, then 1, 2, ...).
  // Subsequent log(Event, payload) calls record under this cycle until the next
  // begin_cycle. Thread-safe.
  std::uint64_t begin_cycle();
  std::uint64_t current_cycle() const;

  // Append one record. The first overload pins an explicit cycle; the second
  // uses the current cycle. Both are thread-safe and flush the stream per line
  // (a trace must survive a crash to be replayable; append volume is low).
  void log(std::uint64_t cycle, Event event, nlohmann::json payload);
  void log(Event event, nlohmann::json payload);

  bool good() const;                     // a requested file opened (always true otherwise)
  std::uint64_t record_count() const;    // total records appended (incl. evicted)
  std::vector<Record> snapshot() const;  // ring-buffer contents, oldest first
  nlohmann::json snapshot_json() const;  // the ring buffer as a JSON array

 private:
  void do_append(std::uint64_t cycle, Event event, nlohmann::json&& payload);  // mu_ HELD

  mutable std::mutex mu_;
  std::chrono::steady_clock::time_point start_;
  std::ostream* out_ = nullptr;          // borrowed, or == file_.get()
  std::unique_ptr<std::ofstream> file_;  // owned when constructed from a path
  bool file_ok_ = true;
  std::size_t ring_capacity_ = 0;
  std::deque<Record> ring_;
  std::uint64_t cycle_ = 0;
  bool cycle_started_ = false;
  std::uint64_t record_count_ = 0;
};

}  // namespace glance
