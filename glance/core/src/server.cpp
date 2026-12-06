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
    has_state_ = false;
    return false;
  }
  auto state = scraper_->scrape(img);
  if (!state) {
    frame_ = img;
    has_state_ = false;
    return false;
  }
  frame_ = img;
  note_state(*state);
  return true;
}

void ScreenshotService::note_state(const TableState& state) {
  // Feed the betting tracker this frame, then carry its cross-frame output
  // (action log + pre-blind stacks + hand id) into the state JSON additively.
  tracker_.observe(state);
  state_json_ = to_json(state);
  attach_hand_log(state_json_, tracker_);
  has_state_ = true;
}

}  // namespace glance
