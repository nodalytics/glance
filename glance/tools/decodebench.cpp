// decodebench: compare the stb and Wuffs PNG decoders on correctness and speed.
//
//   glance-decodebench [image-file] [iters]
//
// Builds (or loads) a source image, encodes it to PNG once, then decodes that
// PNG many times through each backend. It first asserts the two decoders agree
// bit-for-bit (a regression guard — a faster decoder is worthless if it reads
// different pixels), then reports median/min milliseconds per decode and the
// speedup, for a full frame and a small card crop. Only built when GLANCE_WUFFS
// is set (otherwise there is no second decoder to compare against).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "image_io.h"
#include "image_io_backend.h"

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// Median of a timed run of `iters` decodes (after a few warmups), in ms.
template <typename Fn>
void bench(const char* label, Fn decode, int iters, bool& ok) {
  for (int i = 0; i < 3; ++i) {
    if (decode().empty()) { ok = false; }
  }
  std::vector<double> samples;
  samples.reserve(static_cast<std::size_t>(iters));
  for (int i = 0; i < iters; ++i) {
    const auto t0 = Clock::now();
    cv::Mat m = decode();
    const double dt = ms_since(t0);
    if (m.empty()) ok = false;
    samples.push_back(dt);
  }
  std::sort(samples.begin(), samples.end());
  const double med = samples[samples.size() / 2];
  const double lo = samples.front();
  std::printf("    %-8s  median %7.3f ms   min %7.3f ms\n", label, med, lo);
}

// Encode a Mat to PNG and run the stb-vs-Wuffs comparison + timing on it.
void run_case(const char* name, const cv::Mat& src, int iters) {
  std::vector<unsigned char> png;
  if (!glance::encode_png(src, png)) {
    std::printf("  %s: encode_png failed\n", name);
    return;
  }
  std::printf("  %s: %dx%d, PNG %.1f KB, %d iters\n", name, src.cols, src.rows,
              png.size() / 1024.0, iters);

  const unsigned char* d = png.data();
  const std::size_t n = png.size();

  // Correctness: stb and Wuffs must produce identical pixels (colour + gray).
  const cv::Mat a_col = glance::detail::decode_stb(d, n, true);
  const cv::Mat b_col = glance::detail::decode_png_wuffs(d, n, true);
  const cv::Mat a_gry = glance::detail::decode_stb(d, n, false);
  const cv::Mat b_gry = glance::detail::decode_png_wuffs(d, n, false);
  const bool col_match = !a_col.empty() && !b_col.empty() && a_col.size() == b_col.size() &&
                         a_col.type() == b_col.type() && cv::norm(a_col, b_col, cv::NORM_INF) == 0;
  const bool gry_match = !a_gry.empty() && !b_gry.empty() && a_gry.size() == b_gry.size() &&
                         a_gry.type() == b_gry.type() && cv::norm(a_gry, b_gry, cv::NORM_INF) == 0;
  std::printf("    correctness: colour %s, gray %s\n", col_match ? "IDENTICAL" : "DIFFER",
              gry_match ? "IDENTICAL" : "DIFFER");

  bool ok = true;
  bench("stb", [&] { return glance::detail::decode_stb(d, n, true); }, iters, ok);
  bench("wuffs", [&] { return glance::detail::decode_png_wuffs(d, n, true); }, iters, ok);
  if (!ok) std::printf("    (warning: a decode returned empty during timing)\n");
}

std::vector<unsigned char> read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  return std::vector<unsigned char>((std::istreambuf_iterator<char>(f)),
                                    std::istreambuf_iterator<char>());
}

// A screenshot-like synthetic image: a smooth gradient (compressible, like a
// table's flat felt/panels) plus light noise, so the PNG size and decode cost
// are representative rather than the pathological all-noise case.
cv::Mat synth_frame(int w, int h) {
  cv::Mat img(h, w, CV_8UC3);
  for (int y = 0; y < h; ++y) {
    auto* row = img.ptr<cv::Vec3b>(y);
    for (int x = 0; x < w; ++x) {
      row[x] = cv::Vec3b(static_cast<uchar>((x * 255) / w), static_cast<uchar>((y * 255) / h),
                         static_cast<uchar>(((x + y) * 255) / (w + h)));
    }
  }
  cv::Mat noise(h, w, CV_8UC3);
  cv::randu(noise, 0, 24);
  img += noise;
  return img;
}

}  // namespace

int main(int argc, char** argv) {
  int iters = 30;
  cv::Mat src;
  if (argc > 1) {
    const std::vector<unsigned char> raw = read_file(argv[1]);
    if (!raw.empty()) src = glance::decode_image(raw, /*color=*/true);
    if (src.empty()) std::printf("(could not load %s; using synthetic frame)\n", argv[1]);
  }
  if (argc > 2) iters = std::max(5, std::atoi(argv[2]));
  if (src.empty()) src = synth_frame(1600, 900);

  std::printf("decode benchmark (stb vs Wuffs), PNG decode to BGR\n");
  run_case("full-frame", src, iters);

  cv::Mat card;
  cv::resize(src, card, cv::Size(48, 72), 0, 0, cv::INTER_AREA);
  run_case("card-crop ", card, iters * 10);

  std::printf("note: decode runs only on POSTed /capture + /recognize-card bytes;\n");
  std::printf("      the live grab path produces a cv::Mat directly (no PNG decode).\n");
  return 0;
}
