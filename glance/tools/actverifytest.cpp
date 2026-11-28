// Tests the closed loop (ControlService::act_and_verify): inject an action,
// re-grab the same source, verify the effect, and trace it. Two parts:
//   1. the null backend — the action lands but there is nothing to re-grab, so
//      it degrades cleanly (acted, not recaptured, no verify);
//   2. end to end over a fake screen that replays two REAL ACR frames (ss.jpeg
//      then img.jpeg) through the real scraper + acr mapping: a client grab
//      reads the river, the loop re-grabs the pre-flop frame, and the verify
//      sees the state change. Part 2 self-skips when the research images are
//      absent (like acrtest).

#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "control.h"
#include "control_service.h"
#include "image_io.h"
#include "scraper.h"
#include "trace_logger.h"
#include "verify.h"

namespace fs = std::filesystem;

#ifndef GLANCE_ACR_PACKAGE_DIR
#define GLANCE_ACR_PACKAGE_DIR "packages/acr"
#endif
#ifndef GLANCE_RESEARCH_DIR
#define GLANCE_RESEARCH_DIR "../research"
#endif

static int failures = 0;
#define CHECK(cond, msg)                  \
  do {                                    \
    if (cond) {                           \
      std::printf("  ok: %s\n", msg);     \
    } else {                              \
      std::printf("  FAIL: %s\n", msg);   \
      ++failures;                         \
    }                                     \
    std::fflush(stdout);                  \
  } while (0)

namespace {

// A screen that replays a fixed list of frames: each grab returns the next one.
class FakeScreen : public glance::control::Screen {
 public:
  std::vector<cv::Mat> frames;
  std::size_t idx = 0;
  bool grab(int, int, int, int, cv::Mat& out) override { return next(out); }
  bool grab_all(cv::Mat& out) override { return next(out); }
  bool display_size(int& w, int& h) override {
    w = 1600;
    h = 900;
    return true;
  }
  std::string backend_name() const override { return "fake"; }

 private:
  bool next(cv::Mat& out) {
    if (idx >= frames.size() || frames[idx].empty()) return false;
    out = frames[idx++].clone();
    return true;
  }
};

class FakeInput : public glance::control::Input {
 public:
  void move_to(int, int) override {}
  void click(int, int, Button) override {}
  bool press_key(const std::string&) override { return true; }
  bool type_text(const std::string&) override { return true; }
};

}  // namespace

int main() {
  using glance::ActExpectation;
  using glance::ControlService;

  std::printf("actverifytest: null backend degrades cleanly\n");
  {
    glance::TableScraper scraper;
    auto backend = std::make_shared<glance::control::Backend>(glance::control::make_null());
    ControlService ctrl(&scraper, backend);
    ControlService::ClickRequest cr;
    cr.use_coords = true;
    cr.x = 10;
    cr.y = 20;
    ControlService::ActVerify out;
    std::string err;
    const bool ok = ctrl.act_and_verify(cr, {ActExpectation::Kind::kChanged, ""}, out, &err);
    CHECK(ok && out.acted, "the action is injected over the null backend");
    CHECK(!out.recaptured && !out.verify,
          "no live grab to repeat -> not recaptured, no verify (degraded, not an error)");
  }

  std::printf("actverifytest: end-to-end over real ACR frames\n");
  const std::string mapping = std::string(GLANCE_ACR_PACKAGE_DIR) + "/mappings/6max.json";
  const std::string ss = std::string(GLANCE_RESEARCH_DIR) + "/test_images/ss.jpeg";
  const std::string img = std::string(GLANCE_RESEARCH_DIR) + "/test_images/img.jpeg";
  if (!fs::exists(ss) || !fs::exists(img)) {
    std::printf("  (skip: research images not present)\n");
    std::printf(failures ? "actverifytest: FAIL (%d)\n" : "actverifytest: PASS\n", failures);
    return failures ? 1 : 0;
  }

  auto screen = std::make_shared<FakeScreen>();
  screen->frames = {glance::load_image(ss, /*color=*/true), glance::load_image(img, /*color=*/true)};
  auto backend = std::make_shared<glance::control::Backend>();
  backend->name = "fake";
  backend->screen = screen;
  backend->input = std::make_shared<FakeInput>();

  glance::TableScraper scraper;
  CHECK(scraper.load_mapping(mapping), "acr mapping loads");
  glance::TraceLogger log(/*ring_capacity=*/64);
  ControlService ctrl(&scraper, backend);
  ctrl.set_trace_logger(&log);

  // The client's pre-action grab: frame 0 (ss.jpeg, a river) -> "before".
  bool found = false;
  std::string err;
  CHECK(ctrl.grab_desktop(found, &err) && found, "first grab parses ss.jpeg (table found)");

  // Act, then the loop re-grabs frame 1 (img.jpeg, pre-flop) -> "after".
  ControlService::ClickRequest cr;
  cr.use_coords = true;
  cr.x = 1;
  cr.y = 1;
  ControlService::ActVerify out;
  const bool ok = ctrl.act_and_verify(cr, {ActExpectation::Kind::kChanged, ""}, out, &err);
  CHECK(ok && out.acted && out.recaptured, "act_and_verify injected and re-grabbed the next frame");
  CHECK(out.verify && out.verify->satisfied, "river -> pre-flop differs, so kChanged is satisfied");
  CHECK(out.verify && !out.verify->changes.empty(), "the verify carries a non-empty field diff");

  // The loop traced a post_state carrying the verify result.
  bool traced = false;
  for (const auto& r : log.snapshot())
    if (r.event == glance::TraceLogger::Event::PostState && r.payload.contains("verify"))
      traced = true;
  CHECK(traced, "the loop traced a post_state with the verify outcome");

  std::printf(failures ? "actverifytest: FAIL (%d)\n" : "actverifytest: PASS\n", failures);
  return failures ? 1 : 0;
}
