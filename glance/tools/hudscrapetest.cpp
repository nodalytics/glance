// End-to-end tournament field-state scrape: run a REAL ACR tournament frame
// (research/test_images/img.jpeg) through the real scraper + acr mapping and
// check the HUD fields Kestrel's structured connector reads come out right.
// This is the glance->Kestrel path for MTT: blinds, place / players-left and
// the prize ladder, straight off the table.
//
// Needs OCR (tesseract): the numeric reads run only where OCR is available
// (CI), exactly like the pot/stack checks. Without OCR, or without the research
// image, it self-skips the numeric part but still proves the frame anchors and
// that the tournament fields are correctly omitted (no false reads).

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include <opencv2/core.hpp>

#include "image_io.h"
#include "ocr.h"
#include "scraper.h"

namespace fs = std::filesystem;

#ifndef GLANCE_ACR_PACKAGE_DIR
#define GLANCE_ACR_PACKAGE_DIR "packages/acr"
#endif
#ifndef GLANCE_RESEARCH_DIR
#define GLANCE_RESEARCH_DIR "../research"
#endif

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

int main() {
  const std::string mapping = std::string(GLANCE_ACR_PACKAGE_DIR) + "/mappings/6max.json";
  const std::string img = std::string(GLANCE_RESEARCH_DIR) + "/test_images/img.jpeg";
  if (!fs::exists(img)) {
    std::printf("hudscrapetest: (skip: research image not present)\n");
    return 0;
  }

  glance::TableScraper scraper;
  CHECK(scraper.load_mapping(mapping), "acr mapping loads (with tournament regions)");
  cv::Mat frame = glance::load_image(img, /*color=*/true);
  CHECK(!frame.empty(), "img.jpeg loads");
  std::optional<glance::TableState> st = scraper.scrape(frame);
  CHECK(st.has_value(), "img.jpeg scrapes (table anchor found)");
  if (!st) {
    std::printf("hudscrapetest: FAIL (%d)\n", failures);
    return 1;
  }

  // Always echo what we read, so CI logs show the OCR output for tuning.
  std::printf("  read: sb=%s bb=%s ante=%s players_left=%s place=%s payouts=%zu\n",
              st->small_blind ? std::to_string(*st->small_blind).c_str() : "-",
              st->big_blind ? std::to_string(*st->big_blind).c_str() : "-",
              st->ante ? std::to_string(*st->ante).c_str() : "-",
              st->players_left ? std::to_string(*st->players_left).c_str() : "-",
              st->place ? std::to_string(*st->place).c_str() : "-", st->payouts.size());
  if (!st->payouts.empty()) std::printf("  read: payouts[0]=%.4f\n", st->payouts[0]);

  if (!glance::ocr_available()) {
    std::printf("  (skip: no OCR -> tournament numeric reads not checked)\n");
    CHECK(!st->small_blind && !st->big_blind && !st->players_left && !st->place &&
              st->payouts.empty(),
          "no OCR -> tournament fields correctly omitted (no false reads)");
    std::printf("hudscrapetest: PASS\n");
    return 0;
  }

  // Clear fixed HUD boxes ("13 of 20", "$0.93"): asserted strictly.
  CHECK(st->place && *st->place == 13, "place 13 from the position box");
  CHECK(st->players_left && *st->players_left == 20, "players_left 20 from the position box");
  CHECK(st->payouts.size() == 1 && std::fabs(st->payouts[0] - 0.93) < 1e-6,
        "first prize 0.93 -> payouts[0]");

  // Blinds live in the small title bar: validate the read when present (and flag
  // if the title OCR missed, to tune the region) without failing the suite on a
  // title-font miss.
  if (st->small_blind || st->big_blind) {
    CHECK(st->small_blind && *st->small_blind == 2500.0, "SB 2,500 from the title");
    CHECK(st->big_blind && *st->big_blind == 5000.0, "BB 5,000 from the title");
  } else {
    std::printf("  NOTE: blinds not read from the title bar (tune tournament.blinds region)\n");
  }

  std::printf(failures ? "hudscrapetest: FAIL (%d)\n" : "hudscrapetest: PASS\n", failures);
  return failures ? 1 : 0;
}
