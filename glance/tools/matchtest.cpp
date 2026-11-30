// Verifies our own sqdiff_normed (#41, toward dropping OpenCV) matches
// cv::matchTemplate(..., TM_SQDIFF_NORMED) within float precision and picks the
// same best (minimum) location, on the pixel types glance actually uses: CV_8UC3
// (BGR grabs/templates) and CV_8UC1 (gray). Pure logic; no display, no OCR.

#include <cstdio>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "template_match.h"

static int failures = 0;
#define CHECK(cond, msg)                \
  do {                                  \
    if (cond) {                         \
      std::printf("  ok: %s\n", msg);   \
    } else {                            \
      std::printf("  FAIL: %s\n", msg); \
      ++failures;                       \
    }                                   \
    std::fflush(stdout);                \
  } while (0)

namespace {

double max_abs_diff(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat d;
  cv::absdiff(a, b, d);
  double mx = 0;
  cv::minMaxLoc(d, nullptr, &mx);
  return mx;
}

void compare(const char* name, const cv::Mat& image, const cv::Mat& tmpl) {
  std::printf("matchtest: %s (image %dx%dx%d, tmpl %dx%d)\n", name, image.cols, image.rows,
              image.channels(), tmpl.cols, tmpl.rows);
  cv::Mat ref;
  cv::matchTemplate(image, tmpl, ref, cv::TM_SQDIFF_NORMED);
  cv::Mat ours = glance::sqdiff_normed(image, tmpl);

  CHECK(ours.rows == ref.rows && ours.cols == ref.cols && ours.type() == CV_32F,
        "  result dims + CV_32F match OpenCV");
  if (ours.rows != ref.rows || ours.cols != ref.cols) return;

  const double md = max_abs_diff(ref, ours);
  CHECK(md < 1e-5, "  every score within 1e-5 of OpenCV");

  cv::Point la, lb;
  cv::minMaxLoc(ref, nullptr, nullptr, &la, nullptr);
  cv::minMaxLoc(ours, nullptr, nullptr, &lb, nullptr);
  CHECK(la == lb, "  same best (minimum) location as OpenCV");
}

}  // namespace

int main() {
  cv::setRNGSeed(12345);

  // BGR (what grabs + templates are): exact sub-template -> a true 0 at (7,9).
  cv::Mat img3(24, 20, CV_8UC3);
  cv::randu(img3, cv::Scalar::all(0), cv::Scalar::all(256));
  compare("bgr exact-subtemplate", img3, img3(cv::Rect(7, 9, 6, 5)).clone());

  // Gray.
  cv::Mat img1(18, 22, CV_8UC1);
  cv::randu(img1, cv::Scalar::all(0), cv::Scalar::all(256));
  compare("gray exact-subtemplate", img1, img1(cv::Rect(5, 3, 8, 4)).clone());

  // A template that is NOT an exact crop (general scores, no perfect 0).
  cv::Mat tmpl3(7, 9, CV_8UC3);
  cv::randu(tmpl3, cv::Scalar::all(0), cv::Scalar::all(256));
  compare("bgr arbitrary-template", img3, tmpl3);

  // Template equal to the whole image (1x1 result).
  compare("bgr full-size", img3, img3.clone());

  std::printf(failures ? "matchtest: FAIL (%d)\n" : "matchtest: PASS\n", failures);
  return failures ? 1 : 0;
}
