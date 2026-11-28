#pragma once

// Card detector: crop each fixed reference card region (the five board cards and
// the two hero cards) out of a table image. Port of the research prototype's
// card_detector.py. The regions are bounding boxes in a 1600x900 reference
// frame; crop_cards scales them to the actual image, pads, clips to the image
// bounds and crops — reusing crop_reference_region (reference_region.h), which
// matches the Python's scale + ties-to-even rounding + padding exactly.

#include <map>
#include <string>

#include <opencv2/core.hpp>

namespace glance {

// The reference frame the card boxes are expressed in (card_detector.py).
inline constexpr int kCardReferenceWidth = 1600;
inline constexpr int kCardReferenceHeight = 900;

class CardDetector {
 public:
  explicit CardDetector(int padding = 3);

  // name -> card crop (a view into `image`, so `image` must outlive the crops;
  // clone a crop to detach it). Scales each reference region to `image`, pads by
  // `padding` (also scaled) and clips to the image. Throws std::invalid_argument
  // on an empty image or an empty crop — the same contract as the Python.
  std::map<std::string, cv::Mat> crop_cards(const cv::Mat& image) const;

  // The reference card regions, name -> box in the 1600x900 frame:
  // board_1..board_5, hero_card_1, hero_card_2.
  static const std::map<std::string, cv::Rect>& card_regions();

  // Write each crop to <dir>/<name>.png (PNG via image_io). Creates `dir`.
  // Returns the number of files written; throws std::runtime_error on a write
  // failure.
  int save_cards(const std::map<std::string, cv::Mat>& crops, const std::string& dir) const;

 private:
  int padding_;
};

}  // namespace glance
