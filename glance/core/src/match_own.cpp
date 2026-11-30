#include "template_match.h"

#include <cfloat>
#include <cmath>

// Our own TM_SQDIFF_NORMED — the one matchTemplate method glance uses — toward
// dropping OpenCV (#41). Computes, for each top-left position (x,y):
//
//   R(x,y) = Σ(T - I)² / sqrt(ΣT² · ΣI²)
//
// over the template window and channels, matching
// cv::matchTemplate(image, tmpl, result, cv::TM_SQDIFF_NORMED) within float
// precision. We accumulate in double (as OpenCV does internally) and store the
// CV_32F result. Handles CV_8U, 1 or 3 channels — the only types glance feeds it
// (BGR grabs/templates, or gray); returns an empty Mat otherwise.

namespace glance {

cv::Mat sqdiff_normed(const cv::Mat& image, const cv::Mat& tmpl) {
  if (image.empty() || tmpl.empty()) return cv::Mat();
  if (image.type() != tmpl.type() || image.depth() != CV_8U) return cv::Mat();
  if (tmpl.cols > image.cols || tmpl.rows > image.rows) return cv::Mat();

  const int ch = image.channels();
  const int th = tmpl.rows, tw = tmpl.cols;
  const int span = tw * ch;  // bytes of one template row (pixels are contiguous within a row)
  const int rows = image.rows - th + 1;
  const int cols = image.cols - tw + 1;

  // ΣT² is constant across positions.
  double sumT2 = 0.0;
  for (int ty = 0; ty < th; ++ty) {
    const uchar* trow = tmpl.ptr<uchar>(ty);
    for (int k = 0; k < span; ++k) {
      const double t = trow[k];
      sumT2 += t * t;
    }
  }

  cv::Mat result(rows, cols, CV_32F);
  for (int y = 0; y < rows; ++y) {
    float* out = result.ptr<float>(y);
    for (int x = 0; x < cols; ++x) {
      const int x0 = x * ch;  // byte offset of the window's left column within a row
      double sumDiff2 = 0.0, sumI2 = 0.0;
      for (int ty = 0; ty < th; ++ty) {
        const uchar* trow = tmpl.ptr<uchar>(ty);
        const uchar* irow = image.ptr<uchar>(y + ty) + x0;
        for (int k = 0; k < span; ++k) {
          const double t = trow[k];
          const double i = irow[k];
          const double d = t - i;
          sumDiff2 += d * d;
          sumI2 += i * i;
        }
      }
      const double denom = std::sqrt(sumT2 * sumI2);
      double r;
      if (denom > DBL_EPSILON)
        r = sumDiff2 / denom;
      else
        r = (sumDiff2 < DBL_EPSILON) ? 0.0 : 1.0;  // degenerate (all-zero) window/template
      out[x] = static_cast<float>(r);
    }
  }
  return result;
}

}  // namespace glance
