// act_steps: translate a poker action (+ an optional raise-TO amount) into the
// /sequence steps glance runs on the table. Pure logic — no display, no mapping.
// A sized raise sets the bet field, types the amount, then clicks raise;
// everything else (fold/call/check/allin, or an unsized raise) is one action
// click. Amount on a non-sizing action is ignored.

#include <cstdio>
#include <optional>

#include <nlohmann/json.hpp>

#include "act_steps.h"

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

static nlohmann::json act(const std::string& name) {
  nlohmann::json j;
  j["action"] = name;
  return j;
}
static nlohmann::json type_step(const std::string& text) {
  nlohmann::json j;
  j["type"] = text;
  return j;
}

int main() {
  using glance::act_steps;
  using nlohmann::json;

  {
    json want = json::array();
    want.push_back(act("fold"));
    CHECK(act_steps("fold", std::nullopt) == want, "fold -> one action click");
  }
  {
    json want = json::array();
    want.push_back(act("call"));
    CHECK(act_steps("call", std::nullopt) == want, "call -> one action click");
  }
  {
    json want = json::array();
    want.push_back(act("check"));
    CHECK(act_steps("check", std::nullopt) == want, "check -> one action click");
  }
  {
    json want = json::array();
    want.push_back(act("raise"));
    CHECK(act_steps("raise", std::nullopt) == want, "raise without amount -> unsized click");
  }
  {
    json want = json::array();
    want.push_back(act("bet_field"));
    want.push_back(type_step("200"));
    want.push_back(act("raise"));
    CHECK(act_steps("raise", 200.0) == want, "raise 200 -> set bet_field, type 200, click raise");
  }
  {
    json want = json::array();
    want.push_back(act("bet_field"));
    want.push_back(type_step("37.5"));
    want.push_back(act("raise"));
    CHECK(act_steps("raise", 37.5) == want, "raise 37.5 -> non-integral amount kept minimal");
  }
  {
    json want = json::array();
    want.push_back(act("bet_field"));
    want.push_back(type_step("150"));
    want.push_back(act("bet"));
    CHECK(act_steps("bet", 150.0) == want, "bet 150 is sized like a raise");
  }
  {
    json want = json::array();
    want.push_back(act("call"));
    CHECK(act_steps("call", 200.0) == want, "amount on a non-sizing action is ignored");
  }
  {
    json want = json::array();
    want.push_back(act("allin"));
    CHECK(act_steps("allin", 500.0) == want, "allin is a single click, never sized");
  }

  std::printf(failures ? "acttest: FAIL (%d)\n" : "acttest: PASS\n", failures);
  return failures ? 1 : 0;
}
