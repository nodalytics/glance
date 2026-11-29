// Tests the FlowRunner: a popup-robust, template-anchored flow over the
// platform backend. Unlike sequence() (a flat, unconditional click-list), a
// flow GRABS the screen and finds target TEMPLATES in the grab, so an occluding
// banner makes a target "not present" rather than causing a blind misclick, and
// an overlay can be dismissed only when it is actually there.
//
// Pure unit tests over a fake Screen (replays synthetic frames) + a recording
// Input (captures the injected clicks/keys/text). No display, no real sleeping.

#include <cstdio>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "control.h"
#include "flow.h"
#include "image_io.h"

namespace fs = std::filesystem;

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

// A screen that replays frames; once past the last, it keeps returning it (so a
// step that waits for an element sees it stay once it has appeared).
class FakeScreen : public glance::control::Screen {
 public:
  std::vector<cv::Mat> frames;
  std::size_t idx = 0;
  int grabs = 0;
  bool grab(int, int, int, int, cv::Mat& out) override { return next(out); }
  bool grab_all(cv::Mat& out) override { return next(out); }
  bool display_size(int& w, int& h) override {
    w = 1280;
    h = 800;
    return true;
  }
  std::string backend_name() const override { return "fake"; }

 private:
  bool next(cv::Mat& out) {
    ++grabs;
    if (frames.empty() || frames.back().empty()) return false;
    const cv::Mat& f = idx < frames.size() ? frames[idx] : frames.back();
    out = f.clone();
    if (idx + 1 < frames.size()) ++idx;
    return true;
  }
};

class RecordingInput : public glance::control::Input {
 public:
  struct Click {
    int x, y;
    Button b;
  };
  std::vector<Click> clicks;
  std::vector<std::string> keys;
  std::vector<std::string> typed;
  void move_to(int, int) override {}
  void click(int x, int y, Button b) override { clicks.push_back({x, y, b}); }
  bool press_key(const std::string& k) override {
    keys.push_back(k);
    return true;
  }
  bool type_text(const std::string& t) override {
    typed.push_back(t);
    return true;
  }
};

// A black frame with one filled white square = a findable "button". Returns the
// square's screen-absolute centre via cx/cy.
cv::Mat frame_with_square(int w, int h, int sx, int sy, int side, int& cx, int& cy) {
  cv::Mat m(h, w, CV_8UC3, cv::Scalar(0, 0, 0));
  m(cv::Rect(sx, sy, side, side)).setTo(cv::Scalar(255, 255, 255));
  cx = sx + side / 2;
  cy = sy + side / 2;
  return m;
}

struct Fakes {
  std::shared_ptr<FakeScreen> screen = std::make_shared<FakeScreen>();
  std::shared_ptr<RecordingInput> input = std::make_shared<RecordingInput>();
  glance::control::Backend backend() {
    glance::control::Backend b;
    b.name = "fake";
    b.screen = screen;
    b.input = input;
    return b;
  }
};

}  // namespace

int main() {
  using glance::FlowRunner;

  // A temp dir to hold the flow's template PNGs (as a package's flow folder would).
  // Portable unique name (no POSIX getpid, which Apple clang rejects here).
  std::mt19937_64 rng{std::random_device{}()};
  fs::path dir = fs::temp_directory_path() / fs::path("glance-flowtest-" + std::to_string(rng()));
  fs::create_directories(dir);

  // --- dismiss present: clicks the overlay close-template at its centre -------
  std::printf("flowtest: dismiss clicks the overlay close-template when present\n");
  {
    int cx = 0, cy = 0;
    cv::Mat frame = frame_with_square(400, 300, 300, 40, 24, cx, cy);  // close "X" top-right
    // the template is a crop of that square
    const std::string tpath = (dir / "close.png").string();
    glance::write_png(tpath, frame(cv::Rect(300, 40, 24, 24)).clone());

    Fakes f;
    f.screen->frames = {frame};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(nlohmann::json::array(
        {nlohmann::json{{"dismiss", {{"template", "close.png"}}}}}));

    CHECK(results.size() == 1 && results[0].ok, "the dismiss step ran ok");
    CHECK(f.input->clicks.size() == 1, "exactly one click was injected");
    if (f.input->clicks.size() == 1) {
      const auto& c = f.input->clicks[0];
      CHECK(std::abs(c.x - cx) <= 1 && std::abs(c.y - cy) <= 1,
            "the click landed on the close-template centre");
    }
  }

  // --- dismiss absent: no overlay -> no click, still ok (regression) ----------
  std::printf("flowtest: dismiss skips (no click) when the overlay is absent\n");
  {
    cv::Mat black(300, 400, CV_8UC3, cv::Scalar(0, 0, 0));  // close.png is NOT here
    Fakes f;
    f.screen->frames = {black};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(
        nlohmann::json::array({nlohmann::json{{"dismiss", {{"template", "close.png"}}}}}));
    CHECK(results.size() == 1 && results[0].ok, "the dismiss step ran ok (nothing to dismiss)");
    CHECK(f.input->clicks.empty(), "no click was injected when the overlay is absent");
  }

  // --- click{template} present: clicks the target centre ----------------------
  std::printf("flowtest: click{template} clicks the target centre when present\n");
  {
    int cx = 0, cy = 0;
    cv::Mat frame = frame_with_square(500, 300, 200, 150, 30, cx, cy);
    glance::write_png((dir / "target.png").string(), frame(cv::Rect(200, 150, 30, 30)).clone());
    Fakes f;
    f.screen->frames = {frame};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(
        nlohmann::json::array({nlohmann::json{{"click", {{"template", "target.png"}}}}}));
    CHECK(results.size() == 1 && results[0].ok, "the click step ran ok");
    CHECK(f.input->clicks.size() == 1, "exactly one click was injected");
    if (f.input->clicks.size() == 1)
      CHECK(std::abs(f.input->clicks[0].x - cx) <= 1 && std::abs(f.input->clicks[0].y - cy) <= 1,
            "the click landed on the target centre");
  }

  // --- click{template} absent: occlusion-safe (NO blind click) ----------------
  std::printf("flowtest: click{template} does NOT click when the target is absent\n");
  {
    cv::Mat black(300, 500, CV_8UC3, cv::Scalar(0, 0, 0));  // target.png is not present
    Fakes f;
    f.screen->frames = {black};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(
        nlohmann::json::array({nlohmann::json{{"click", {{"template", "target.png"}}}}}));
    CHECK(results.size() == 1 && !results[0].ok,
          "the click step reports failure (target not present)");
    CHECK(f.input->clicks.empty(), "NO click injected (a banner over the target cannot misclick)");
  }

  // --- wait_for present-eventually: polls until the element appears -----------
  std::printf("flowtest: wait_for succeeds once the template appears within timeout\n");
  {
    int cx = 0, cy = 0;
    cv::Mat ready = frame_with_square(500, 300, 100, 100, 28, cx, cy);
    cv::Mat black(300, 500, CV_8UC3, cv::Scalar(0, 0, 0));
    glance::write_png((dir / "ready.png").string(), ready(cv::Rect(100, 100, 28, 28)).clone());
    Fakes f;
    f.screen->frames = {black, black, ready};  // the element shows up on the 3rd grab
    FlowRunner runner(f.backend(), dir.string());
    runner.set_sleeper([](int) {});  // don't actually sleep
    auto results = runner.run(nlohmann::json::array({nlohmann::json{
        {"wait_for", {{"template", "ready.png"}, {"timeout_ms", 5000}, {"poll_ms", 100}}}}}));
    CHECK(results.size() == 1 && results[0].ok, "wait_for reports ok once the element appeared");
    CHECK(f.input->clicks.empty(), "wait_for only observes - it injects no input");
    CHECK(f.screen->grabs >= 3, "wait_for polled until the element appeared");
  }

  // --- wait_for timeout: the element never appears -> fail (no hang) -----------
  std::printf("flowtest: wait_for fails on timeout when the template never appears\n");
  {
    cv::Mat black(300, 500, CV_8UC3, cv::Scalar(0, 0, 0));
    Fakes f;
    f.screen->frames = {black};  // stays black forever
    FlowRunner runner(f.backend(), dir.string());
    runner.set_sleeper([](int) {});
    auto results = runner.run(nlohmann::json::array({nlohmann::json{
        {"wait_for", {{"template", "ready.png"}, {"timeout_ms", 300}, {"poll_ms", 100}}}}}));
    CHECK(results.size() == 1 && !results[0].ok, "wait_for reports failure on timeout");
    CHECK(results.size() == 1 && results[0].error.find("timeout") != std::string::npos,
          "the error says it timed out");
    CHECK(f.input->clicks.empty(), "no input injected on timeout");
  }

  // --- keyboard: key / type ---------------------------------------------------
  std::printf("flowtest: key presses the named key\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(nlohmann::json::array({nlohmann::json{{"key", "Return"}}}));
    CHECK(results.size() == 1 && results[0].ok, "the key step ran ok");
    CHECK(f.input->keys.size() == 1 && f.input->keys[0] == "Return", "pressed Return");
  }

  std::printf("flowtest: type types the literal text\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    auto results = runner.run(nlohmann::json::array({nlohmann::json{{"type", "hello@x.com"}}}));
    CHECK(results.size() == 1 && results[0].ok, "the type step ran ok");
    CHECK(f.input->typed.size() == 1 && f.input->typed[0] == "hello@x.com", "typed the literal text");
  }

  // --- type_secret: runtime injection, never stored in the flow ---------------
  std::printf("flowtest: type_secret types the resolved secret, never storing it in the flow\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    const std::string kFakeSecret = "dummy-test-secret!42";  // never a real credential
    runner.set_secret_resolver([&](const std::string& n, bool& found) {
      found = (n == "ACR_PASSWORD");
      return found ? kFakeSecret : std::string();
    });
    auto results =
        runner.run(nlohmann::json::array({nlohmann::json{{"type_secret", "ACR_PASSWORD"}}}));
    CHECK(results.size() == 1 && results[0].ok, "the type_secret step ran ok");
    CHECK(f.input->typed.size() == 1 && f.input->typed[0] == kFakeSecret,
          "typed the resolved secret");
    CHECK(results[0].request.dump().find(kFakeSecret) == std::string::npos,
          "the secret value is NOT echoed into the step result");
  }

  std::printf("flowtest: type_secret fails when the secret is unknown\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    runner.set_secret_resolver([](const std::string&, bool& found) {
      found = false;
      return std::string();
    });
    auto results = runner.run(nlohmann::json::array({nlohmann::json{{"type_secret", "NOPE"}}}));
    CHECK(results.size() == 1 && !results[0].ok, "the step fails when the secret is unknown");
    CHECK(f.input->typed.empty(), "no text typed when the secret is unknown");
  }

  // --- wait_ms: a fixed pause via the injected sleeper ------------------------
  std::printf("flowtest: wait_ms sleeps the requested duration\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    std::vector<int> slept;
    runner.set_sleeper([&](int ms) { slept.push_back(ms); });
    auto results = runner.run(nlohmann::json::array({nlohmann::json{{"wait_ms", 250}}}));
    CHECK(results.size() == 1 && results[0].ok, "the wait_ms step ran ok");
    CHECK(slept.size() == 1 && slept[0] == 250, "slept for the requested 250 ms");
  }

  // --- click{x,y}: raw-coordinate fallback ------------------------------------
  std::printf("flowtest: click{x,y} clicks the raw coordinate\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    auto results =
        runner.run(nlohmann::json::array({nlohmann::json{{"click", {{"x", 640}, {"y", 400}}}}}));
    CHECK(results.size() == 1 && results[0].ok, "the raw click ran ok");
    CHECK(f.input->clicks.size() == 1 && f.input->clicks[0].x == 640 && f.input->clicks[0].y == 400,
          "clicked the raw coordinate (640,400)");
  }

  // --- launch: start an application via the injected launcher -----------------
  std::printf("flowtest: launch invokes the launcher with the path\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    std::vector<std::string> launched;
    runner.set_launcher([&](const std::string& path, std::string&) {
      launched.push_back(path);
      return true;
    });
    auto results = runner.run(
        nlohmann::json::array({nlohmann::json{{"launch", "C:/ACR Poker/ACRPoker.exe"}}}));
    CHECK(results.size() == 1 && results[0].ok, "the launch step ran ok");
    CHECK(launched.size() == 1 && launched[0] == "C:/ACR Poker/ACRPoker.exe",
          "launched the given path");
  }

  std::printf("flowtest: launch fails when the launcher reports failure\n");
  {
    Fakes f;
    f.screen->frames = {cv::Mat(10, 10, CV_8UC3, cv::Scalar(0, 0, 0))};
    FlowRunner runner(f.backend(), dir.string());
    runner.set_launcher([](const std::string&, std::string& err) {
      err = "could not start";
      return false;
    });
    auto results = runner.run(nlohmann::json::array({nlohmann::json{{"launch", "nope"}}}));
    CHECK(results.size() == 1 && !results[0].ok, "the launch step fails when the launcher fails");
  }

  fs::remove_all(dir);
  std::printf(failures ? "flowtest: FAIL (%d)\n" : "flowtest: PASS\n", failures);
  return failures ? 1 : 0;
}
