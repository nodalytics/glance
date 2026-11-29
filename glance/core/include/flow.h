#pragma once

#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "control.h"

namespace glance {

// FlowRunner — an ordered, popup-robust script over the platform backend.
//
// Unlike ControlService::sequence() (a flat, unconditional click-list that
// never observes between steps), a flow GRABS the screen and finds target
// TEMPLATES in the grab, then injects input. Because a click targets a template
// rather than a fixed coordinate, an occluding banner makes the target "not
// present" (the step waits) instead of causing a blind misclick, and an overlay
// can be dismissed only when it is actually on screen.
//
// Steps are a JSON array; the first matching key wins:
//   {"wait_ms": N}                                             sleep N ms
//   {"wait_for": {"template":"x.png","area":[x1,y1,x2,y2]?,    poll grabs until the
//                 "threshold":t?,"timeout_ms":N?,"poll_ms":N?}}  template appears (else fail)
//   {"click": {"template":"x.png","area":[..]?,"threshold":t?}} click the match centre
//   {"click": {"x":X,"y":Y,"button":B?}}                       raw-coordinate click
//   {"dismiss": {"template":"x.png","area":[..]?,              click the match centre IF
//                "threshold":t?}}                                present, else skip (ok)
//   {"key": "Return"}                                          one named key press
//   {"type": "literal text"}                                   type a literal string
//   {"type_secret": "ACR_PASSWORD"}                            type a runtime secret (never stored)
//   {"launch": "C:/App/App.exe"}                               start an application (from startup)
//
// Templates are loaded from `template_dir` (a package's flow-template folder).
// Grabs are whole-desktop (screen-absolute), matching the maximized-client case.
struct FlowStepResult {
  nlohmann::json request;  // the step, verbatim
  bool ok = false;
  std::string error;
  nlohmann::json detail;  // e.g. {"found":true,"x":..,"y":..}
};

class FlowRunner {
 public:
  // Resolves {"type_secret":"NAME"} to its value at run time; return "" (or set
  // the out-bool via the overload) when unknown. Never stored in the flow file.
  using SecretResolver = std::function<std::string(const std::string& name, bool& found)>;
  // Injected so tests don't actually block; default is a real sleep.
  using Sleeper = std::function<void(int ms)>;
  // Starts an application (the {"launch":"path"} step). Default spawns a
  // detached process (launch.h); injected in tests so nothing is really started.
  using Launcher = std::function<bool(const std::string& path, std::string& err)>;

  FlowRunner(control::Backend backend, std::string template_dir, double default_threshold = 0.08);

  void set_secret_resolver(SecretResolver r);
  void set_sleeper(Sleeper s);
  void set_launcher(Launcher l);

  std::vector<FlowStepResult> run(const nlohmann::json& steps);

 private:
  control::Backend backend_;
  std::string template_dir_;
  double default_threshold_;
  SecretResolver secrets_;
  Sleeper sleeper_;
  Launcher launcher_;
};

}  // namespace glance
