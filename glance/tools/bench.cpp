// glance-bench: full end-to-end latency, per stage and total, in milliseconds
// (#30). One cycle of operating an app is: grab the window -> process it into
// state -> serve it over the API -> act back. This times each stage and the
// live-loop total, so the number a bot actually pays is visible, not just the
// ~2 ms per-card figure.
//
//   glance-bench [image] [iters]
//
// It loads the shipped ACR mapping and times `scrape` on a real ACR grab (the
// research ss.jpeg, or a synthetic frame when the research tree is absent), so
// the "process" number is meaningful everywhere. grab + act need a control
// backend with a live display: on a headless host (null backend / no DISPLAY)
// they are skipped with a note; under Xvfb or on a desktop they are real. The
// API round-trip spins up the real server on loopback. Prints milliseconds.
//
// Not a ctest (it prints measurements, not pass/fail). OCR availability and the
// host should be noted when recording the numbers — scrape excludes OCR where
// tesseract is absent (e.g. the lab), includes it where present (CI).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>
#include <thread>

#include "control.h"
#include "control_service.h"
#include "image_io.h"
#include "ocr.h"
#include "scraper.h"
#include "server.h"
#include "server_control.h"
#include "server_dashboard.h"

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

#ifndef GLANCE_ACR_PACKAGE_DIR
#define GLANCE_ACR_PACKAGE_DIR "packages/acr"
#endif
#ifndef GLANCE_RESEARCH_DIR
#define GLANCE_RESEARCH_DIR "../research"
#endif

namespace {

// A sink the timed lambdas feed, so the optimizer can't delete the work. It is
// observed once at the end (an unlikely branch on its value), which keeps the
// accumulation — and thus every timed call — live without a volatile (C++20
// deprecates compound ops on volatile).
long long g_sink = 0;

struct Stat {
  double median = 0, min = 0, max = 0;
  int n = 0;
};

double ms_since(Clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

template <typename F>
Stat timeit(int iters, F&& f) {
  for (int i = 0; i < 3; ++i) f();  // warm up
  std::vector<double> s;
  s.reserve(static_cast<std::size_t>(iters));
  for (int i = 0; i < iters; ++i) {
    const auto t0 = Clock::now();
    f();
    s.push_back(ms_since(t0));
  }
  std::sort(s.begin(), s.end());
  return {s[s.size() / 2], s.front(), s.back(), iters};
}

void row(const char* label, const Stat& st) {
  std::printf("  %-30s %9.3f %9.3f %9.3f   (n=%d)\n", label, st.median, st.min, st.max, st.n);
}

// A screenshot-like synthetic frame (gradient + light noise), used when the
// research ACR image is not present.
cv::Mat synth_frame(int w, int h) {
  cv::Mat img(h, w, CV_8UC3);
  for (int y = 0; y < h; ++y) {
    auto* r = img.ptr<cv::Vec3b>(y);
    for (int x = 0; x < w; ++x)
      r[x] = cv::Vec3b(static_cast<uchar>((x * 255) / w), static_cast<uchar>((y * 255) / h),
                       static_cast<uchar>(((x + y) * 255) / (w + h)));
  }
  cv::Mat noise(h, w, CV_8UC3);
  cv::randu(noise, 0, 24);
  img += noise;
  return img;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string mapping = std::string(GLANCE_ACR_PACKAGE_DIR) + "/mappings/6max.json";
  int iters = 50;
  if (argc > 2) iters = std::max(10, std::atoi(argv[2]));

  glance::TableScraper scraper;
  if (!scraper.load_mapping(mapping)) {
    std::fprintf(stderr, "glance-bench: mapping load failed: %s\n", scraper.error().c_str());
    return 1;
  }

  std::string frame_src = std::string(GLANCE_RESEARCH_DIR) + "/test_images/ss.jpeg";
  if (argc > 1) frame_src = argv[1];
  cv::Mat frame = fs::exists(frame_src) ? glance::load_image(frame_src, /*color=*/true) : cv::Mat();
  if (frame.empty()) {
    frame = synth_frame(1600, 900);
    frame_src = "synthetic 1600x900";
  }

  auto be = glance::control::make_default();
  int dw = 0, dh = 0;
  const bool has_display = be.screen && be.screen->display_size(dw, dh) && dw > 0 && dh > 0;

  std::printf("glance end-to-end latency (milliseconds)\n");
  std::printf("  frame:   %dx%d (%s)\n", frame.cols, frame.rows, frame_src.c_str());
  std::printf("  OCR:     %s%s\n", glance::ocr_available() ? "yes" : "no",
              glance::ocr_available() ? "" : " (scrape excludes numeric OCR here)");
  std::printf("  control: %s%s\n", be.name.c_str(),
              has_display ? "" : " — no display, grab/act skipped (run under Xvfb or a desktop)");
  std::printf("  %-30s %9s %9s %9s\n", "stage", "median", "min", "max");

  // --- process: scrape one frame into state (template match + card vision + OCR) ---
  const Stat scrape = timeit(iters, [&] {
    auto s = scraper.scrape(frame);
    g_sink += s ? static_cast<long long>(s->seats.size()) : 0;
  });
  row("scrape (process)", scrape);

  // --- serialize the state to JSON ---
  Stat serialize{};
  if (auto st0 = scraper.scrape(frame)) {
    serialize = timeit(iters * 4, [&] { g_sink += static_cast<long long>(glance::to_json(*st0).dump().size()); });
  }
  row("serialize (state -> JSON)", serialize);

  // --- decode PNG (POST path only; the live loop never does this) ---
  std::vector<unsigned char> png;
  glance::encode_png(frame, png);
  const Stat decode = timeit(iters, [&] { g_sink += glance::decode_image(png, /*color=*/true).cols; });
  row("decode PNG [POST-path only]", decode);

  // --- grab + act (need a live display) ---
  Stat grab{}, act{};
  if (has_display) {
    const int gw = std::min(dw, 1600), gh = std::min(dh, 900);
    grab = timeit(iters, [&] {
      cv::Mat m;
      be.screen->grab(0, 0, gw, gh, m);
      g_sink += m.cols;
    });
    row("grab (backend XGetImage)", grab);
    act = timeit(iters, [&] {
      be.input->move_to(dw / 2, dh / 2);
      be.input->click(dw / 2, dh / 2);
      g_sink += 1;
    });
    row("act (move + click inject)", act);
  } else {
    std::printf("  grab (backend XGetImage)           — skipped (no display)\n");
    std::printf("  act (move + click inject)          — skipped (no display)\n");
  }

  // --- API round-trip against the real server on loopback ---
  {
    glance::ScreenshotService service(&scraper);
    glance::ControlService control(&scraper);
    glance::ControlRoutes cr(&service, &scraper, &control);
    glance::DashboardRoutes dash(&service, &scraper, &control);
    httplib::Server srv;
    srv.set_payload_max_length(16u * 1024 * 1024);
    cr.install(srv);
    dash.install(srv);
    const int port = srv.bind_to_any_port("127.0.0.1");
    if (port > 0) {
      std::thread th([&] { srv.listen_after_bind(); });
      srv.wait_until_ready();
      httplib::Client cli("127.0.0.1", port);
      const std::string body(reinterpret_cast<const char*>(png.data()), png.size());
      const Stat cap = timeit(std::max(20, iters / 2),
                              [&] { g_sink += cli.Post("/capture", body, "application/octet-stream") ? 1 : 0; });
      row("POST /capture round-trip", cap);
      const Stat get = timeit(iters * 2, [&] { g_sink += cli.Get("/state") ? 1 : 0; });
      row("GET /state round-trip", get);
      srv.stop();
      th.join();
    } else {
      std::printf("  POST /capture round-trip           — skipped (could not bind a port)\n");
    }
  }

  // --- the live autonomous loop a bot pays (no HTTP, no PNG decode) ---
  const double live = grab.median + scrape.median + serialize.median + act.median;
  std::printf("  %-30s %9.3f%s\n", "LIVE LOOP (grab+scrape+ser+act)", live,
              has_display ? "" : "   (scrape+serialize only; grab/act need a display)");
  std::printf("note: the live grab loop produces a cv::Mat directly — PNG decode and the\n"
              "      /capture round-trip run only on uploaded images, not the live loop.\n");
  // Observe g_sink so none of the timed work is optimized away; the sentinel is
  // never actually hit, so this returns 0.
  return (g_sink == std::numeric_limits<long long>::min()) ? 1 : 0;
}
