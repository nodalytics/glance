#include "server.h"

#include "hand_tracker_json.h"
#include "image_io.h"
#include "scraper.h"

namespace glance {

ScreenshotService::ScreenshotService(TableScraper* scraper) : scraper_(scraper) {}

bool ScreenshotService::update(const std::vector<unsigned char>& data) {
  if (data.empty() || !scraper_) return false;
  cv::Mat img = decode_image(data, /*color=*/true);
  if (img.empty()) {
    std::lock_guard<std::mutex> g(mu_);
    has_state_ = false;
    return false;
  }
  // The shared scraper is serialized by the caller (ControlRoutes io lock);
  // scrape outside mu_, then publish the result under it.
  auto state = scraper_->scrape(img);
  std::lock_guard<std::mutex> g(mu_);
  if (!state) {
    frame_ = img;
    has_state_ = false;
    return false;
  }
  frame_ = img;
  note_state_locked(*state);
  return true;
}

void ScreenshotService::note_state(const TableState& state) {
  std::lock_guard<std::mutex> g(mu_);
  note_state_locked(state);
}

void ScreenshotService::note_state_locked(const TableState& state) {
  // Feed the betting tracker this frame, then carry its cross-frame output
  // (action log + pre-blind stacks + hand id) into the state JSON additively.
  tracker_.observe(state);
  state_json_ = to_json(state);
  attach_hand_log(state_json_, tracker_);
  has_state_ = true;
}

bool ScreenshotService::has_state() const {
  std::lock_guard<std::mutex> g(mu_);
  return has_state_;
}

nlohmann::json ScreenshotService::state_json() const {
  std::lock_guard<std::mutex> g(mu_);
  return state_json_;  // a copy; never a reference into the member
}

cv::Mat ScreenshotService::last_frame() const {
  std::lock_guard<std::mutex> g(mu_);
  return frame_;  // shallow (ref-counted) copy of the header under the lock
}

}  // namespace glance
