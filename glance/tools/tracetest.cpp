// Unit tests for the north-star trace logger (trace_logger.h) and its wiring
// into ControlService. Feeds synthetic operate cycles — a grab, a hand-built
// TableState, an action, a post-action state — then asserts the emitted JSONL
// parses and carries the right fields, cycle ids and order. Then drives a real
// ControlService over the null backend and asserts an injected action and a
// client capture are recorded.
//
// Pure logic + the null control backend: no display, no tesseract, so it runs
// everywhere ctest does.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "control.h"
#include "control_service.h"
#include "scraper.h"
#include "trace_logger.h"

using glance::ControlService;
using glance::TableScraper;
using glance::TableState;
using glance::TraceLogger;
using glance::to_json;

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

// Parse a JSONL string into one JSON object per non-empty line.
std::vector<nlohmann::json> parse_lines(const std::string& text) {
  std::vector<nlohmann::json> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    out.push_back(nlohmann::json::parse(line));
  }
  return out;
}

// A small, fully-populated flop state the way the scraper would hand it over.
TableState sample_state() {
  TableState st;
  st.max_players = 6;
  glance::Seat hero;
  hero.index = 0;
  hero.cards = {"Ah", "Kd"};
  hero.stack = 1000.0;
  hero.in_hand = true;
  glance::Seat villain;
  villain.index = 1;
  villain.stack = 1500.0;
  villain.in_hand = true;
  st.seats = {hero, villain};
  st.total_pot = 150.0;
  st.my_turn = true;
  st.call_value = 50.0;
  st.game_stage = "Flop";
  st.board = {"2c", "7d", "Ts"};
  return st;
}

// Does `scores` list the right event in the right slot?
bool event_at(const std::vector<nlohmann::json>& recs, std::size_t i, const char* want) {
  return i < recs.size() && recs[i].value("event", std::string()) == want;
}

}  // namespace

static void test_jsonl_shape_and_order() {
  std::printf("tracetest: JSONL shape, fields, cycles and order\n");
  std::ostringstream oss;
  TraceLogger log(oss, /*ring_capacity=*/8);

  const std::uint64_t c0 = log.begin_cycle();
  CHECK(c0 == 0, "first begin_cycle() returns cycle 0");

  nlohmann::json grab;
  grab["source"] = "capture";
  grab["frame"] = {{"w", 1920}, {"h", 1080}};
  grab["table_found"] = true;
  log.log(TraceLogger::Event::Grab, grab);

  const TableState st = sample_state();
  log.log(TraceLogger::Event::State, to_json(st));

  nlohmann::json action;
  action["action"] = "call";
  action["x"] = 100;
  action["y"] = 200;
  action["kind"] = "button";
  log.log(TraceLogger::Event::Action, action);

  log.log(TraceLogger::Event::PostState, to_json(st));

  const std::uint64_t c1 = log.begin_cycle();
  CHECK(c1 == 1, "second begin_cycle() returns cycle 1");
  log.log(TraceLogger::Event::Action, action);

  CHECK(log.record_count() == 5, "record_count() counts every appended record");

  const auto recs = parse_lines(oss.str());
  CHECK(recs.size() == 5, "five JSONL lines, each a parseable JSON object");

  // Every record carries the four fields with the right types.
  bool shape_ok = true;
  std::int64_t prev_ts = -1;
  bool ts_sorted = true;
  for (const auto& r : recs) {
    shape_ok = shape_ok && r.contains("ts_us") && r["ts_us"].is_number_integer() &&
               r.contains("cycle") && r["cycle"].is_number_integer() && r.contains("event") &&
               r["event"].is_string() && r.contains("payload");
    const std::int64_t ts = r.value("ts_us", std::int64_t{-1});
    if (ts < prev_ts) ts_sorted = false;
    prev_ts = ts;
  }
  CHECK(shape_ok, "each record has ts_us, cycle, event and payload");
  CHECK(ts_sorted, "monotonic ts_us is non-decreasing across records");

  // The events are in the exact order they were logged.
  CHECK(event_at(recs, 0, "grab") && event_at(recs, 1, "state") && event_at(recs, 2, "action") &&
            event_at(recs, 3, "post_state") && event_at(recs, 4, "action"),
        "events appear in logged order: grab, state, action, post_state, action");

  // Cycle ids: first four under cycle 0, the last under cycle 1.
  CHECK(recs[0]["cycle"] == 0 && recs[1]["cycle"] == 0 && recs[2]["cycle"] == 0 &&
            recs[3]["cycle"] == 0 && recs[4]["cycle"] == 1,
        "records carry the cycle open when they were logged");

  // Payloads round-trip: the state and the action survived verbatim.
  const auto& state_payload = recs[1]["payload"];
  CHECK(state_payload.value("pot", 0.0) == 150.0 &&
            state_payload.value("stage", std::string()) == "Flop" &&
            state_payload.contains("board") && state_payload["board"].size() == 3,
        "the state payload is the full to_json(TableState)");
  const auto& action_payload = recs[2]["payload"];
  CHECK(action_payload.value("action", std::string()) == "call" &&
            action_payload.value("x", 0) == 100 && action_payload.value("kind", std::string()) ==
                                                       "button",
        "the action payload carries name, coords and kind");
}

static void test_ring_buffer() {
  std::printf("tracetest: bounded ring buffer evicts oldest\n");
  TraceLogger log(/*ring_capacity=*/2);  // in-memory only
  for (int i = 0; i < 5; ++i) {
    nlohmann::json p;
    p["i"] = i;
    log.log(TraceLogger::Event::Grab, p);
  }
  CHECK(log.record_count() == 5, "record_count() counts all 5, even evicted ones");
  const auto snap = log.snapshot();
  CHECK(snap.size() == 2, "ring keeps only its capacity (2)");
  CHECK(snap.size() == 2 && snap[0].payload.value("i", -1) == 3 &&
            snap[1].payload.value("i", -1) == 4,
        "ring holds the two most recent records (i=3, i=4)");
  const auto arr = log.snapshot_json();
  CHECK(arr.is_array() && arr.size() == 2, "snapshot_json() is a JSON array of the ring");
}

static void test_event_names() {
  std::printf("tracetest: event names\n");
  CHECK(std::string(TraceLogger::event_name(TraceLogger::Event::Grab)) == "grab" &&
            std::string(TraceLogger::event_name(TraceLogger::Event::State)) == "state" &&
            std::string(TraceLogger::event_name(TraceLogger::Event::Action)) == "action" &&
            std::string(TraceLogger::event_name(TraceLogger::Event::PostState)) == "post_state",
        "event_name maps the four kinds to their JSONL strings");
}

static void test_non_throwing_payload() {
  std::printf("tracetest: a non-UTF-8 payload never throws from the trace path\n");
  // A key string or OCR'd name need not be valid UTF-8. The trace write must
  // not throw (the action it records has already been injected): bad bytes are
  // replaced, and the emitted line still parses.
  std::ostringstream oss;
  TraceLogger log(oss, /*ring_capacity=*/4);
  nlohmann::json p;
  p["text"] = std::string("\xff\xfe");  // not valid UTF-8
  bool threw = false;
  try {
    log.log(TraceLogger::Event::Action, p);
  } catch (...) {
    threw = true;
  }
  CHECK(!threw, "logging an invalid-UTF-8 payload does not throw");
  bool parses = false;
  try {
    const auto r = nlohmann::json::parse(oss.str());
    parses = r.contains("payload");
  } catch (...) {
    parses = false;
  }
  CHECK(parses, "the emitted JSONL line still parses after byte replacement");
}

static void test_file_backed() {
  std::printf("tracetest: file-backed JSONL round-trip\n");
  namespace fs = std::filesystem;
  const fs::path path = fs::temp_directory_path() / "glance_tracetest.jsonl";
  std::error_code ec;
  fs::remove(path, ec);  // start clean (ignore if absent)
  {
    TraceLogger log(path.string(), /*ring_capacity=*/4);
    CHECK(log.good(), "a writable file path opens (good() is true)");
    nlohmann::json p;
    p["k"] = "v";
    log.log(TraceLogger::Event::Grab, p);
    log.log(TraceLogger::Event::Action, p);
  }  // logger closes the file here
  std::ifstream in(path);
  std::stringstream buf;
  buf << in.rdbuf();
  const auto recs = parse_lines(buf.str());
  CHECK(recs.size() == 2, "the file holds exactly the two appended JSONL records");
  CHECK(recs.size() == 2 && event_at(recs, 0, "grab") && event_at(recs, 1, "action"),
        "the file records parse and keep their order");
  fs::remove(path, ec);
}

static void test_control_service_wiring() {
  std::printf("tracetest: ControlService records actions and captures\n");
  TableScraper scraper;  // no mapping: raw clicks and captures still work
  auto backend = std::make_shared<glance::control::Backend>(glance::control::make_null());
  ControlService ctrl(&scraper, backend);

  // No logger attached: existing behaviour is unchanged (and nothing crashes).
  {
    ControlService::ClickRequest cr;
    cr.use_coords = true;
    cr.x = 1;
    cr.y = 2;
    nlohmann::json detail;
    std::string err;
    const bool ok = ctrl.click(cr, detail, &err);
    CHECK(ok, "raw click works with no trace logger attached");
  }

  TraceLogger log(/*ring_capacity=*/32);
  ctrl.set_trace_logger(&log);

  // A client capture that found the table: opens cycle 0, logs a grab.
  ctrl.externally_parsed(true, cv::Point(5, 7));

  // A raw action click under the current cycle.
  {
    ControlService::ClickRequest cr;
    cr.use_coords = true;
    cr.x = 10;
    cr.y = 20;
    cr.button = 1;
    nlohmann::json detail;
    std::string err;
    const bool ok = ctrl.click(cr, detail, &err);
    CHECK(ok, "raw click succeeds over the null backend");
  }

  // A second capture that did NOT find the table: opens cycle 1.
  ctrl.externally_parsed(false, cv::Point(0, 0));

  // A key press under cycle 1.
  {
    ControlService::KeyRequest kr;
    kr.keysym = "Return";
    std::string err;
    const bool ok = ctrl.key(kr, &err);
    CHECK(ok, "key press succeeds over the null backend");
  }

  const auto snap = log.snapshot();
  CHECK(snap.size() == 4, "capture + action + capture + action = 4 records");

  // grab (cycle 0, found), action click (cycle 0), grab (cycle 1, not found),
  // action key (cycle 1).
  bool ok_order = snap.size() == 4 && snap[0].event == TraceLogger::Event::Grab &&
                  snap[0].cycle == 0 && snap[1].event == TraceLogger::Event::Action &&
                  snap[1].cycle == 0 && snap[2].event == TraceLogger::Event::Grab &&
                  snap[2].cycle == 1 && snap[3].event == TraceLogger::Event::Action &&
                  snap[3].cycle == 1;
  CHECK(ok_order, "a grab opens each cycle and actions log under the current cycle");

  if (snap.size() == 4) {
    const auto& g0 = snap[0].payload;
    CHECK(g0.value("source", std::string()) == "capture" && g0.value("table_found", false) &&
              g0.contains("origin") && g0["origin"].value("x", 0) == 5 &&
              g0["origin"].value("y", 0) == 7,
          "the capture grab records source, table_found and the anchored origin");

    const auto& a1 = snap[1].payload;
    CHECK(a1.value("type", std::string()) == "click" && a1.value("x", 0) == 10 &&
              a1.value("y", 0) == 20 && a1.value("kind", std::string()) == "raw" &&
              a1.value("backend", std::string()) == "null",
          "the click action records coords, kind and the backend");

    const auto& g2 = snap[2].payload;
    CHECK(!g2.value("table_found", true) && !g2.contains("origin"),
          "a capture with no table records table_found=false and no origin");

    const auto& a3 = snap[3].payload;
    CHECK(a3.value("type", std::string()) == "key" && a3.value("key", std::string()) == "Return",
          "the key action records the keysym");
  }
}

int main() {
  test_jsonl_shape_and_order();
  test_ring_buffer();
  test_event_names();
  test_non_throwing_payload();
  test_file_backed();
  test_control_service_wiring();
  std::printf("tracetest: %s (%d failure%s)\n", failures ? "FAILED" : "passed", failures,
              failures == 1 ? "" : "s");
  return failures ? 1 : 0;
}
