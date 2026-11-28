#include "card_detector.h"

#include <filesystem>
#include <stdexcept>
#include <utility>

#include "image_io.h"          // write_png
#include "reference_region.h"  // crop_reference_region

namespace glance {

namespace {

// The card boxes as (x1,y1,x2,y2) in the 1600x900 reference frame, straight
// from card_detector.py, converted to cv::Rect(x, y, w, h).
const std::map<std::string, cv::Rect>& regions_impl() {
  static const std::map<std::string, cv::Rect> kRegions = [] {
    auto box = [](int x1, int y1, int x2, int y2) { return cv::Rect(x1, y1, x2 - x1, y2 - y1); };
    return std::map<std::string, cv::Rect>{
        {"board_1", box(545, 380, 646, 523)},   {"board_2", box(648, 380, 750, 523)},
        {"board_3", box(752, 380, 853, 523)},   {"board_4", box(855, 380, 956, 523)},
        {"board_5", box(958, 380, 1058, 523)},  {"hero_card_1", box(752, 632, 840, 741)},
        {"hero_card_2", box(812, 632, 915, 741)},
    };
  }();
  return kRegions;
}

}  // namespace

CardDetector::CardDetector(int padding) : padding_(padding) {}

const std::map<std::string, cv::Rect>& CardDetector::card_regions() { return regions_impl(); }

std::map<std::string, cv::Mat> CardDetector::crop_cards(const cv::Mat& image) const {
  if (image.empty()) throw std::invalid_argument("CardDetector: empty image");
  std::map<std::string, cv::Mat> crops;
  for (const auto& [name, box] : regions_impl()) {
    // crop_reference_region scales the box from the 1600x900 frame to `image`,
    // pads (also scaled), clips to the image, and throws on an empty crop.
    crops[name] = crop_reference_region(image, cv::Size(kCardReferenceWidth, kCardReferenceHeight),
                                        box, padding_);
  }
  return crops;
}

int CardDetector::save_cards(const std::map<std::string, cv::Mat>& crops,
                             const std::string& dir) const {
  std::filesystem::create_directories(dir);
  int written = 0;
  for (const auto& [name, crop] : crops) {
    const std::string path = (std::filesystem::path(dir) / (name + ".png")).string();
    if (!write_png(path, crop)) throw std::runtime_error("CardDetector: could not write " + path);
    ++written;
  }
  return written;
}

}  // namespace glance
