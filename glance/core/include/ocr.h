#pragma once

#include <string>
#include <optional>
#include <vector>
#include <opencv2/core.hpp>

namespace glance {

// Turn one OCR text line into a non-negative number.
// '$' and 'B' are ignored. A comma is a thousands separator when groups are
// three digits ("1,200" -> 1200, "1,200.50" -> 1200.5) and a decimal mark
// otherwise ("12,5" -> 12.5). "1.200,50" uses the last separator as decimal.
// A minus sign, an empty line, or leftover extra dots yield nullopt.
// Does not run tesseract.
std::optional<double> parse_ocr_number_text(const std::string& text);

// Read a number (stack sizes, pot, bet amounts) from a region of a screenshot
// with tesseract. Returns std::nullopt when OCR is unavailable or yields no
// parseable number.
std::optional<double> ocr_number(const cv::Mat& region);

// One word tesseract recognized: its text, confidence in [0,1], and bounding
// box (x,y = top-left, in pixels of the image passed to ocr_words). The box
// lets a parser place the word geometrically (see ocr_table_parser.h); it is
// zero when not populated.
struct OcrWord {
  std::string text;
  double confidence = 0.0;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

// Run tesseract on an (already prepared) image with the given page
// segmentation mode and character whitelist, returning every recognized word
// with its confidence (tesseract's TSV output). Empty when OCR is
// unavailable or nothing was read.
std::vector<OcrWord> ocr_words(const cv::Mat& image, int psm, const std::string& whitelist);

// True when OCR support was compiled in and the tesseract binary is present.
bool ocr_available();

// Pre-process an OCR region: enlarge to a fixed width, grayscale, binarize at
// a fixed threshold. Tuned for dark-plate text (seat stacks, the HUD title
// bar). Returns the transformed copy.
cv::Mat prepare_for_ocr(const cv::Mat& region);

// Same enlarge+grayscale, but Otsu binarization: adapts the threshold per
// region so light digits on the green felt (the pot) read as well as dark-
// plate text. Use for single-number regions (pot/stacks/bets), not the small
// HUD title bar (Otsu merges its thin digits).
cv::Mat prepare_for_ocr_otsu(const cv::Mat& region);

}  // namespace glance
