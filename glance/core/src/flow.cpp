#include "flow.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <thread>

#include <opencv2/core.hpp>

#include "launch.h"
#include "template_match.h"

namespace glance {
namespace {

namespace fs = std::filesystem;

// Grab the desktop, load the step's template, and find it. On success sets
// `center` to the match centre (screen-absolute, since a whole-desktop grab is
// already in screen space) and returns true. On "not present" returns false
// with err == "not present"; any other failure returns false with a diagnostic.
bool locate_template(control::Backend& backend, const std::string& template_dir,
                     const nlohmann::json& spec, double default_threshold, cv::Point& center,
                     std::string& err) {
  if (!backend.screen) {
    err = "no screen backend";
    return false;
  }
  if (!spec.is_object() || !spec.contains("template") || !spec["template"].is_string()) {
    err = "step needs a string \"template\"";
    return false;
  }
  cv::Mat frame;
  if (!backend.screen->grab_all(frame) || frame.empty()) {
    err = "grab failed";
    return false;
  }
  const std::string tpath = (fs::path(template_dir) / spec["template"].get<std::string>()).string();
  cv::Mat tmpl = load_template(tpath);
  if (tmpl.empty()) {
    err = "template not loadable: " + tpath;
    return false;
  }
  const double thr = spec.value("threshold", default_threshold);
  std::optional<MatchResult> m;
  if (spec.contains("area") && spec["area"].is_array() && spec["area"].size() == 4) {
    const auto& a = spec["area"];
    m = find_template_in_area(frame, tmpl, thr, a[0].get<int>(), a[1].get<int>(), a[2].get<int>(),
                              a[3].get<int>());
  } else {
    m = find_template(frame, tmpl, thr);
  }
  if (!m) {
    err = "not present";
    return false;
  }
  center = cv::Point(m->location.x + tmpl.cols / 2, m->location.y + tmpl.rows / 2);
  return true;
}

}  // namespace

FlowRunner::FlowRunner(control::Backend backend, std::string template_dir, double default_threshold)
    : backend_(std::move(backend)),
      template_dir_(std::move(template_dir)),
      default_threshold_(default_threshold) {
  sleeper_ = [](int ms) {
    if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  };
  launcher_ = [](const std::string& path, std::string& err) { return spawn_detached(path, err); };
}

void FlowRunner::set_secret_resolver(SecretResolver r) { secrets_ = std::move(r); }
void FlowRunner::set_sleeper(Sleeper s) { sleeper_ = std::move(s); }
void FlowRunner::set_launcher(Launcher l) { launcher_ = std::move(l); }

std::vector<FlowStepResult> FlowRunner::run(const nlohmann::json& steps) {
  std::vector<FlowStepResult> out;
  if (!steps.is_array()) return out;
  for (const auto& step : steps) {
    FlowStepResult r;
    r.request = step;

    if (step.contains("wait_ms")) {
      if (step["wait_ms"].is_number()) {
        sleeper_(step["wait_ms"].get<int>());
        r.ok = true;
      } else {
        r.ok = false;
        r.error = "\"wait_ms\" must be a number";
      }
    } else if (step.contains("wait_for")) {
      const auto& spec = step["wait_for"];
      const int timeout = spec.value("timeout_ms", 5000);
      const int poll = std::max(1, spec.value("poll_ms", 200));
      int elapsed = 0;
      cv::Point c;
      std::string err;
      bool found = false;
      for (;;) {
        found = locate_template(backend_, template_dir_, spec, default_threshold_, c, err);
        if (found || err != "not present") break;  // found, or a real error -> stop
        if (elapsed >= timeout) break;              // timed out
        sleeper_(poll);
        elapsed += poll;
      }
      if (found) {
        r.ok = true;
        r.detail = {{"found", true}, {"x", c.x}, {"y", c.y}, {"waited_ms", elapsed}};
      } else if (err != "not present") {
        r.ok = false;
        r.error = err;  // bad template / grab failure
      } else {
        r.ok = false;
        r.error = "timeout waiting for template";
        r.detail = {{"waited_ms", elapsed}};
      }
    } else if (step.contains("click")) {
      const auto& spec = step["click"];
      if (spec.is_object() && spec.contains("template")) {
        cv::Point c;
        std::string err;
        if (locate_template(backend_, template_dir_, spec, default_threshold_, c, err)) {
          if (backend_.input) backend_.input->click(c.x, c.y, control::Input::Left);
          r.ok = true;
          r.detail = {{"found", true}, {"x", c.x}, {"y", c.y}};
        } else {
          // Occlusion-safe: a missing/covered target does NOT click blindly.
          r.ok = false;
          r.error = err;
        }
      } else if (spec.is_object() && spec.contains("x") && spec.contains("y")) {
        const int x = spec["x"].get<int>();
        const int y = spec["y"].get<int>();
        const int btn = spec.value("button", static_cast<int>(control::Input::Left));
        if (backend_.input)
          backend_.input->click(x, y, static_cast<control::Input::Button>(btn));
        r.ok = static_cast<bool>(backend_.input);
        if (!r.ok) r.error = "no input backend";
        r.detail = {{"x", x}, {"y", y}};
      } else {
        r.ok = false;
        r.error = "click needs a \"template\" or an \"x\"/\"y\"";
      }
    } else if (step.contains("dismiss")) {
      cv::Point c;
      std::string err;
      if (locate_template(backend_, template_dir_, step["dismiss"], default_threshold_, c, err)) {
        if (backend_.input) backend_.input->click(c.x, c.y, control::Input::Left);
        r.ok = true;
        r.detail = {{"found", true}, {"x", c.x}, {"y", c.y}};
      } else if (err == "not present") {
        r.ok = true;  // dismiss is optional: no overlay on screen == nothing to do
        r.detail = {{"found", false}};
      } else {
        r.ok = false;
        r.error = err;
      }
    } else if (step.contains("key")) {
      if (step["key"].is_string()) {
        const bool ok = backend_.input && backend_.input->press_key(step["key"].get<std::string>());
        r.ok = ok;
        if (!ok) r.error = "key press failed (no input backend?)";
      } else {
        r.ok = false;
        r.error = "\"key\" must be a string";
      }
    } else if (step.contains("type")) {
      if (step["type"].is_string()) {
        const bool ok = backend_.input && backend_.input->type_text(step["type"].get<std::string>());
        r.ok = ok;
        if (!ok) r.error = "type failed (no input backend?)";
      } else {
        r.ok = false;
        r.error = "\"type\" must be a string";
      }
    } else if (step.contains("type_secret")) {
      if (!step["type_secret"].is_string()) {
        r.ok = false;
        r.error = "\"type_secret\" must be a string";
      } else if (!secrets_) {
        r.ok = false;
        r.error = "no secret resolver configured";
      } else {
        bool found = false;
        const std::string val = secrets_(step["type_secret"].get<std::string>(), found);
        if (!found) {
          r.ok = false;
          r.error = "unknown secret";  // never names the value
        } else {
          const bool ok = backend_.input && backend_.input->type_text(val);
          r.ok = ok;
          if (!ok) r.error = "type failed (no input backend?)";
        }
      }
    } else if (step.contains("launch")) {
      if (step["launch"].is_string()) {
        std::string e;
        const bool ok = launcher_ && launcher_(step["launch"].get<std::string>(), e);
        r.ok = ok;
        if (!ok) r.error = e.empty() ? "launch failed (no launcher)" : e;
      } else {
        r.ok = false;
        r.error = "\"launch\" must be a string path";
      }
    } else {
      r.ok = false;
      r.error = "unknown step";
    }

    out.push_back(r);
  }
  return out;
}

}  // namespace glance
