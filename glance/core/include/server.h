#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>

#include "hand_tracker.h"

namespace glance {

class TableScraper;

// A stateful screenshot service: it holds the last screenshot and the table
// state parsed from it. Callers POST a screenshot (PNG/JPEG bytes) via the
// server and read back the parsed state.
class ScreenshotService {
 public:
  explicit ScreenshotService(TableScraper* scraper);
  // Accept raw image bytes, decode, and (re)parse the table state.
  // Returns false when the bytes do not decode or the table is not found.
  bool update(const std::vector<unsigned char>& data);
  // Record an already-scraped table state: feed the betting tracker and rebuild
  // the state JSON with the synthesized action log + pre-blind stacks. Shared by
  // the /capture path (update) and the /grab path (where ControlService has
  // already scraped the grabbed frame), so both carry the tracked state.
  void note_state(const TableState& state);
  bool has_state() const;
  // Return COPIES under the lock, never references into the members: a reader
  // (GET /state, /frame.png) must not observe state that update()/note_state()
  // is concurrently rebuilding (review SEC-1).
  nlohmann::json state_json() const;
  cv::Mat last_frame() const;

 private:
  // Assumes mu_ is held: run the tracker and rebuild state_json_ from `state`.
  void note_state_locked(const TableState& state);
  TableScraper* scraper_;
  mutable std::mutex mu_;  // guards frame_, state_json_, has_state_, tracker_
  cv::Mat frame_;
  nlohmann::json state_json_;
  bool has_state_ = false;
  // Cross-frame betting tracker: observe() is fed each successful scrape so the
  // state JSON can carry the synthesized action log + pre-blind stacks.
  HandTracker tracker_;
};

}  // namespace glance
