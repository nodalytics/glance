#include "trace_logger.h"

#include <ios>
#include <utility>

namespace glance {

const char* TraceLogger::event_name(Event e) {
  switch (e) {
    case Event::Grab:
      return "grab";
    case Event::State:
      return "state";
    case Event::Action:
      return "action";
    case Event::PostState:
      return "post_state";
  }
  return "unknown";
}

nlohmann::json TraceLogger::Record::to_json() const {
  nlohmann::json j;
  j["ts_us"] = ts_us;
  j["cycle"] = cycle;
  j["event"] = event_name(event);
  j["payload"] = payload;
  return j;
}

TraceLogger::TraceLogger(std::size_t ring_capacity)
    : start_(std::chrono::steady_clock::now()), ring_capacity_(ring_capacity) {}

TraceLogger::TraceLogger(std::ostream& out, std::size_t ring_capacity)
    : start_(std::chrono::steady_clock::now()), out_(&out), ring_capacity_(ring_capacity) {}

TraceLogger::TraceLogger(const std::string& path, std::size_t ring_capacity)
    : start_(std::chrono::steady_clock::now()), ring_capacity_(ring_capacity) {
  file_ = std::make_unique<std::ofstream>(path, std::ios::out | std::ios::app);
  if (file_->is_open() && file_->good()) {
    out_ = file_.get();
    file_ok_ = true;
  } else {
    file_.reset();
    file_ok_ = false;
  }
}

std::uint64_t TraceLogger::begin_cycle() {
  std::lock_guard<std::mutex> g(mu_);
  if (cycle_started_) ++cycle_;
  cycle_started_ = true;
  return cycle_;
}

std::uint64_t TraceLogger::current_cycle() const {
  std::lock_guard<std::mutex> g(mu_);
  return cycle_;
}

void TraceLogger::log(std::uint64_t cycle, Event event, nlohmann::json payload) {
  std::lock_guard<std::mutex> g(mu_);
  do_append(cycle, event, std::move(payload));
}

void TraceLogger::log(Event event, nlohmann::json payload) {
  std::lock_guard<std::mutex> g(mu_);
  do_append(cycle_, event, std::move(payload));
}

void TraceLogger::do_append(std::uint64_t cycle, Event event, nlohmann::json&& payload) {
  Record rec;
  rec.ts_us = std::chrono::duration_cast<std::chrono::microseconds>(
                  std::chrono::steady_clock::now() - start_)
                  .count();
  rec.cycle = cycle;
  rec.event = event;
  rec.payload = std::move(payload);
  ++record_count_;
  if (out_) {
    // Never throw from the trace path: observability must not break the loop
    // it observes. A payload can carry client/OCR text (a key string, a player
    // name) that is not valid UTF-8; the default dump() would throw on it, and
    // the action it records has already been injected. Replace bad bytes with
    // U+FFFD instead.
    (*out_) << rec.to_json().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)
            << '\n';
    out_->flush();
  }
  if (ring_capacity_ > 0) {
    ring_.push_back(std::move(rec));
    while (ring_.size() > ring_capacity_) ring_.pop_front();
  }
}

bool TraceLogger::good() const {
  std::lock_guard<std::mutex> g(mu_);
  return file_ok_;
}

std::uint64_t TraceLogger::record_count() const {
  std::lock_guard<std::mutex> g(mu_);
  return record_count_;
}

std::vector<TraceLogger::Record> TraceLogger::snapshot() const {
  std::lock_guard<std::mutex> g(mu_);
  return std::vector<Record>(ring_.begin(), ring_.end());
}

nlohmann::json TraceLogger::snapshot_json() const {
  std::lock_guard<std::mutex> g(mu_);
  nlohmann::json arr = nlohmann::json::array();
  for (const auto& r : ring_) arr.push_back(r.to_json());
  return arr;
}

}  // namespace glance
