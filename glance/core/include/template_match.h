#pragma once

#include <string>
#include <vector>
#include <optional>
#include <opencv2/core.hpp>

namespace glance {

// A template match result: the top-left corner of the match, plus the
// normalized match score (TM_SQDIFF_NORMED: 0.0 is a perfect match).
struct MatchResult {
  cv::Point location;
  double score = 0.0;
};

// Load a template image from disk (BGR). Empty Mat on failure.
cv::Mat load_template(const std::string& path);

// Find a template in an image with TM_SQDIFF_NORMED. A match is reported when
// the best score is at or below threshold.
std::optional<MatchResult> find_template(const cv::Mat& image, const cv::Mat& template_img, double threshold);

// Find a template inside a sub-rectangle of an image (the search area).
std::optional<MatchResult> find_template_in_area(const cv::Mat& image, const cv::Mat& template_img,
                                                 double threshold, int x1, int y1, int x2, int y2);

// True when the template is present anywhere in the (clamped) search area.
bool has_template_in_area(const cv::Mat& image, const cv::Mat& template_img, double threshold,
                          int x1, int y1, int x2, int y2);

// Number of positions whose TM_SQDIFF_NORMED score is at or below threshold.
// Used to require a unique anchor hit (the bot's "exactly one topleft corner"
// rule).
int count_template_hits(const cv::Mat& image, const cv::Mat& template_img, double threshold);

// Our own TM_SQDIFF_NORMED — the one matchTemplate method glance uses — as the
// first step toward dropping OpenCV (#41: OpenCV core drags in LAPACK+gfortran
// glance never calls). Result is CV_32F of size
// (image.cols-tmpl.cols+1) x (image.rows-tmpl.rows+1), identical to
// cv::matchTemplate(image, tmpl, result, cv::TM_SQDIFF_NORMED) within float
// precision. Inputs must be the same type, CV_8U, 1 or 3 channels (what glance
// grabs/templates are). Empty Mat on a size/type it cannot handle.
//
//   R(x,y) = Σ(T - I)² / sqrt(ΣT² · ΣI²)   over the template window and channels
//
// Selected in template_match.cpp when GLANCE_OWN_MATCH is defined; cv::matchTemplate
// stays the default until this is proven on the card-vision gates and fast enough.
cv::Mat sqdiff_normed(const cv::Mat& image, const cv::Mat& tmpl);

}  // namespace glance
