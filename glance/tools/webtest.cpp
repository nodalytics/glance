// Dashboard route test: registers the SAME DashboardRoutes (and ControlRoutes,
// for POST /capture) that glance-server installs on an in-process server bound
// to an ephemeral port, then drives it over HTTP:
//
//   * GET /                 embedded HTML
//   * GET /assets/...       embedded CSS/JS with the right content types, 404
//                           for unknown names
//   * GET /info             name/version/ocr/control/mapping/card_vision fields
//   * GET /frame.png        404 before a capture, a PNG after one
//   * POST /recognize-card  400 on garbage bytes, 409 without card_vision
//
// The mapping is a minimal one synthesized into a temp dir (just an anchor
// template), so the test needs no fixtures and no tesseract.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <atomic>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "control_service.h"
#include "image_io.h"
#include "scraper.h"
#include "server.h"
#include "server_control.h"
#include "server_dashboard.h"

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

static bool starts_with(const std::string& s, const std::string& p) {
  return s.rfind(p, 0) == 0;
}

static nlohmann::json parse_or_null(const std::string& body) {
  return nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
}

int main() {
  const fs::path base = fs::temp_directory_path() / ("glance-webtest-" + std::to_string(std::random_device{}()));
  fs::create_directories(base / "templates");

  // A noisy anchor that will not be found in a flat grey frame.
  cv::Mat anchor(24, 24, CV_8UC3);
  cv::randu(anchor, cv::Scalar::all(0), cv::Scalar::all(255));
  glance::write_png((base / "templates" / "anchor.png").string(), anchor);
  nlohmann::json m;
  m["name"] = "webtest";
  m["crop"] = {{"x", 200}, {"y", 100}};
  m["topleft"] = "templates/anchor.png";
  m["actions"] = {{"call", "button:call"}};
  m["window_title"] = "webtest-table";
  {
    std::ofstream out(base / "mapping.json");
    out << m.dump(2) << "\n";
  }

  glance::TableScraper scraper;
  const bool loaded = scraper.load_mapping((base / "mapping.json").string());
  CHECK(loaded, "minimal mapping loads");
  if (!loaded) {
    std::printf("  mapping error: %s\n", scraper.error().c_str());
    fs::remove_all(base);
    return 1;
  }

  glance::ScreenshotService service(&scraper);
  glance::ControlService control(&scraper);
  glance::ControlRoutes control_routes(&service, &scraper, &control);
  glance::DashboardRoutes dashboard(&service, &scraper, &control);

  httplib::Server srv;
  srv.set_payload_max_length(16u * 1024 * 1024);
  control_routes.install(srv);
  dashboard.install(srv);
  const int port = srv.bind_to_any_port("127.0.0.1");
  CHECK(port > 0, "test server binds an ephemeral port");
  if (port <= 0) {
    fs::remove_all(base);
    return 1;
  }
  std::thread serve([&srv]() { srv.listen_after_bind(); });
  srv.wait_until_ready();
  httplib::Client cli("127.0.0.1", port);

  std::printf("webtest: static dashboard\n");
  {
    auto r = cli.Get("/");
    CHECK(r && r->status == 200, "GET / is 200");
    CHECK(r && starts_with(r->get_header_value("Content-Type"), "text/html"),
          "GET / is text/html");
    CHECK(r && r->body.find("<!doctype html>") != std::string::npos,
          "GET / carries the dashboard document");
    CHECK(r && r->body.find("/assets/app.js") != std::string::npos,
          "the dashboard references its embedded script");

    auto js = cli.Get("/assets/app.js");
    CHECK(js && js->status == 200 &&
              starts_with(js->get_header_value("Content-Type"), "text/javascript"),
          "GET /assets/app.js is served as JavaScript");
    // The web dashboard is view/analysis only: input injection (grab, click,
    // key, sequence) belongs to the desktop app, never to the browser. No
    // embedded file may call those routes or link a control page.
    {
      bool clean = true;
      for (const auto* a = glance::web::assets(); a->path; ++a) {
        const std::string body(reinterpret_cast<const char*>(a->data), a->size);
        for (const char* route : {"\"/grab\"", "\"/click\"", "\"/key\"", "\"/sequence\"",
                                  "#/control"}) {
          if (body.find(route) != std::string::npos) {
            std::printf("  (%s references %s)\n", a->path, route);
            clean = false;
          }
        }
      }
      CHECK(clean, "no embedded dashboard file calls a control (input) route");
    }
    auto css = cli.Get("/assets/app.css");
    CHECK(css && css->status == 200 &&
              starts_with(css->get_header_value("Content-Type"), "text/css"),
          "GET /assets/app.css is served as CSS");
    auto missing = cli.Get("/assets/nope.js");
    CHECK(missing && missing->status == 404, "unknown asset is 404");
    auto traversal = cli.Get("/assets/../mapping.json");
    CHECK(!traversal || traversal->status == 404 || traversal->status == 400,
          "a path-traversal asset name is not served");
  }

  std::printf("webtest: GET /info\n");
  {
    auto r = cli.Get("/info");
    CHECK(r && r->status == 200, "GET /info is 200");
    const auto j = r ? parse_or_null(r->body) : nlohmann::json();
    CHECK(j.is_object() && j.value("name", "") == "glance", "/info name is glance");
    CHECK(j.contains("version") && j["version"].is_string() &&
              j["version"].get<std::string>() == GLANCE_VERSION,
          "/info carries the compiled GLANCE_VERSION");
    CHECK(j.contains("ocr_available") && j["ocr_available"].is_boolean(),
          "/info reports ocr_available");
    CHECK(j.contains("control_backend") && j["control_backend"] == control.backend_name(),
          "/info reports the control backend name");
    CHECK(j.contains("mapping") && j["mapping"].value("name", "") == "webtest",
          "/info reports the mapping name");
    CHECK(j.contains("mapping") && j["mapping"]["actions"].is_array() &&
              j["mapping"]["actions"].size() == 1 &&
              j["mapping"]["actions"][0].value("name", "") == "call",
          "/info lists the mapping's named actions");
    CHECK(j.contains("card_vision") && j["card_vision"]["configured"] == false,
          "/info card_vision.configured is false without a card_vision section");
    CHECK(j.contains("control") && j["control"]["backend"] == control.backend_name(),
          "/info carries a control object with the backend name");
    {
      bool has_login = false, has_new_hand = false, has_act = false;
      if (j.contains("control") && j["control"].contains("endpoints") &&
          j["control"]["endpoints"].is_array()) {
        for (const auto& e : j["control"]["endpoints"]) {
          if (e == "/login") has_login = true;
          if (e == "/new_hand") has_new_hand = true;
          if (e == "/act") has_act = true;
        }
      }
      CHECK(has_login && has_new_hand && has_act,
            "/info control.endpoints lists the flat /login, /new_hand, /act paths");
    }
  }

  std::printf("webtest: GET /frame.png\n");
  {
    auto r = cli.Get("/frame.png");
    CHECK(r && r->status == 404, "GET /frame.png is 404 before any capture");

    cv::Mat shot(120, 160, CV_8UC3, cv::Scalar(90, 90, 90));
    std::vector<unsigned char> buf;
    glance::encode_png(shot, buf);
    auto c = cli.Post("/capture", std::string(buf.begin(), buf.end()), "image/png");
    CHECK(c && c->status == 422, "a frame without the table is a 422 capture");
    auto f = cli.Get("/frame.png");
    CHECK(f && f->status == 200 && f->get_header_value("Content-Type") == "image/png",
          "GET /frame.png serves the last captured frame as PNG");
    if (f && f->status == 200) {
      std::vector<unsigned char> png(f->body.begin(), f->body.end());
      cv::Mat back = glance::decode_image(png, /*color=*/true);
      CHECK(back.cols == 160 && back.rows == 120, "the served frame has the captured size");
    }
  }

  std::printf("webtest: ScreenshotService::note_state feeds the tracker (review C1)\n");
  {
    // The grab path scrapes into the shared scraper, then the /grab reply asks
    // the service for the tracked state. note_state() is the shared entry both
    // /capture and /grab use to run the betting tracker and (re)build the state
    // JSON, so a hand fed through it surfaces the action log + hand id and
    // advances frame to frame (before this, only /capture ran the tracker, so a
    // /grab-polling connector saw no action log -- review C1).
    glance::ScreenshotService probe(nullptr);
    auto seat = [](int idx, double stack, std::optional<double> bet,
                   std::vector<std::string> cards, bool in_hand) {
      glance::Seat s;
      s.index = idx;
      s.stack = stack;
      s.bet = bet;
      s.cards = std::move(cards);
      s.in_hand = in_hand;
      return s;
    };
    glance::TableState f;
    f.max_players = 3;
    f.small_blind = 10;
    f.big_blind = 20;
    f.dealer_position = 2;
    f.seats = {seat(0, 290, 10, {"Ah", "Kd"}, true), seat(1, 280, 20, {}, true),
               seat(2, 300, 0, {}, true)};
    probe.note_state(f);  // clean preflop -> hand 1
    CHECK(probe.has_state(), "note_state: has_state after a tracked frame");
    CHECK(probe.state_json().value("hand_id", 0) == 1, "note_state: hand id surfaces (hand 1)");
    CHECK(probe.state_json().contains("actions") && probe.state_json()["actions"].empty(),
          "note_state: no actions at the clean start");
    f.seats[2].bet = 60;  // button raises to 60
    probe.note_state(f);
    CHECK(probe.state_json()["actions"].size() == 1 &&
              probe.state_json()["actions"][0]["kind"] == "raise",
          "note_state: the action log advances across grab-path frames");

    // SEC-1: state_json() returns an INDEPENDENT snapshot (by value), not a live
    // reference into the service's state -- so a reader (GET /state, /frame.png)
    // is never looking at state another thread is rebuilding in note_state().
    // Bind a reference directly to the return: with a by-value return this is a
    // lifetime-extended copy and stays put; a `const&` return would alias the
    // member and change under a later note_state (the race this fix removes).
    static_assert(std::is_same<decltype(probe.state_json()), nlohmann::json>::value,
                  "state_json() must return by value (an independent snapshot)");
    const nlohmann::json& snap = probe.state_json();
    const int snap_hand = snap.value("hand_id", -1);
    glance::TableState nf;
    nf.max_players = 3;
    nf.small_blind = 10;
    nf.big_blind = 20;
    nf.dealer_position = 2;
    nf.seats = {seat(0, 290, 10, {"2c", "7d"}, true), seat(1, 280, 20, {}, true),
                seat(2, 300, 0, {}, true)};  // a NEW deal (different hero cards)
    probe.note_state(nf);
    CHECK(probe.state_json().value("hand_id", 0) == snap_hand + 1,
          "note_state: a new deal advances the hand id");
    CHECK(snap.value("hand_id", -1) == snap_hand,
          "state_json() is an independent snapshot, not a live reference (SEC-1)");

    // Concurrency smoke: readers call state_json()/has_state() while writers
    // call note_state(). With the lock this neither deadlocks, crashes, nor
    // tears a read, and the final state is intact; under a thread sanitizer it
    // is clean. (A no-crash/no-tear check under a normal build.)
    {
      std::atomic<bool> stop{false};
      std::atomic<long> good_reads{0};
      std::vector<std::thread> readers;
      for (int i = 0; i < 3; ++i) {
        readers.emplace_back([&]() {
          while (!stop) {
            nlohmann::json s = probe.state_json();
            if (probe.has_state() && s.contains("hand_id")) ++good_reads;
          }
        });
      }
      std::vector<std::thread> writers;
      for (int i = 0; i < 3; ++i) {
        writers.emplace_back([&]() {
          for (int k = 0; k < 1500; ++k) probe.note_state((k & 1) ? f : nf);
        });
      }
      for (auto& t : writers) t.join();  // writers finish their fixed work
      stop = true;                       // then release the readers
      for (auto& t : readers) t.join();
      CHECK(good_reads > 0 && probe.has_state(),
            "concurrent readers + writers: no crash/tear, state intact (SEC-1)");
    }
  }

  std::printf("webtest: POST /recognize-card\n");
  {
    auto e = cli.Post("/recognize-card", "", "application/octet-stream");
    CHECK(e && e->status == 400, "empty body is 400");
    auto g = cli.Post("/recognize-card", std::string("definitely not an image"),
                      "application/octet-stream");
    CHECK(g && g->status == 400, "garbage bytes are 400");
    CHECK(g && parse_or_null(g->body).contains("error"), "the 400 carries a JSON error");

    cv::Mat card(80, 56, CV_8UC3, cv::Scalar(250, 250, 250));
    cv::putText(card, "A", {6, 26}, cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 0, 0), 2);
    std::vector<unsigned char> buf;
    glance::encode_png(card, buf);
    auto n = cli.Post("/recognize-card?slot=board1", std::string(buf.begin(), buf.end()),
                      "image/png");
    CHECK(n && n->status == 409, "a valid crop without card_vision is 409");
    CHECK(n && parse_or_null(n->body).contains("error"), "the 409 carries a JSON error");
  }

  // decode_image() is the untrusted-bytes boundary (POST /capture,
  // /recognize-card). It must return an empty Mat — never crash or attempt a
  // huge allocation — on malformed/hostile input.
  std::printf("webtest: decode_image hardening (untrusted bytes)\n");
  {
    // Sanity: a valid PNG still decodes, so the guards don't reject real input.
    cv::Mat ok_img(12, 20, CV_8UC3, cv::Scalar(40, 90, 160));
    std::vector<unsigned char> ok_png;
    glance::encode_png(ok_img, ok_png);
    cv::Mat good = glance::decode_image(ok_png, /*color=*/true);
    CHECK(good.cols == 20 && good.rows == 12 && good.channels() == 3,
          "decode_image accepts a valid PNG");

    // Truncated PNG: valid signature, body cut off.
    const std::vector<unsigned char> truncated(ok_png.begin(), ok_png.begin() + 30);
    CHECK(glance::decode_image(truncated, true).empty(), "decode_image rejects a truncated PNG");

    // A non-image blob and a wrong-magic blob (GIF signature).
    const std::string junk = "definitely not an image, just some text bytes";
    CHECK(glance::decode_image(reinterpret_cast<const unsigned char*>(junk.data()), junk.size(),
                               true)
              .empty(),
          "decode_image rejects a non-image blob");
    const std::vector<unsigned char> gif = {'G', 'I', 'F', '8', '9', 'a', 0x00, 0x00};
    CHECK(glance::decode_image(gif, true).empty(), "decode_image rejects a wrong-magic (GIF) blob");

    // A tiny crafted PNG header claiming 100000x100000: the dimension cap must
    // reject it before any large allocation (a decompression bomb).
    const std::vector<unsigned char> bomb = {
        0x89, 'P',  'N',  'G',  0x0D, 0x0A, 0x1A, 0x0A,  // PNG signature
        0x00, 0x00, 0x00, 0x0D, 'I',  'H',  'D',  'R',   // IHDR, length 13
        0x00, 0x01, 0x86, 0xA0,                          // width  = 100000
        0x00, 0x01, 0x86, 0xA0,                          // height = 100000
        0x08, 0x02, 0x00, 0x00, 0x00,                    // 8-bit RGB, deflate, no filter/interlace
        0x00, 0x00, 0x00, 0x00};                         // CRC placeholder
    CHECK(glance::decode_image(bomb, true).empty(),
          "decode_image rejects an oversized-dimension header (decompression bomb)");

    // A real, valid 16-bit RGBA PNG at the 4096 dimension cap: the header
    // passes the geometry check, but decoding would inflate to ~128 MB
    // (4096*4096*4*2). STBI_MAX_DIMENSIONS + the per-decode allocation budget
    // must fail it to an empty Mat, not OOM. (Tiny committed asset — solid
    // colour compresses to ~140 KB but blows up on decode.)
#ifdef GLANCE_WEBTEST_DATA_DIR
    {
      const fs::path bomb_file =
          fs::path(GLANCE_WEBTEST_DATA_DIR) / "decode_budget_bomb_16bit_4096.png";
      if (fs::exists(bomb_file)) {
        const auto sz = static_cast<std::size_t>(fs::file_size(bomb_file));
        std::vector<unsigned char> bytes(sz);
        std::ifstream bf(bomb_file, std::ios::binary);
        if (sz) bf.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
        CHECK(sz > 0 && sz < 2u * 1024 * 1024, "budget-bomb asset is a small file");
        const cv::Mat decoded = glance::decode_image(bytes, true);
#ifdef GLANCE_WUFFS
        // Colour PNG goes through Wuffs, which streams the zlib data (no stb
        // 16-bit intermediate) and bounds its allocations to the per-decode
        // budget via the AllocPixbuf/AllocWorkbuf overrides. So this input
        // decodes to a budget-bounded image, or is refused — never an unbounded
        // allocation; the ~128 MB bomb cannot form.
        const long long kBudget = 96LL * 1024 * 1024;
        const bool bounded =
            decoded.empty() ||
            (decoded.cols <= 4096 && decoded.rows <= 4096 &&
             static_cast<long long>(decoded.total()) * static_cast<long long>(decoded.elemSize()) <=
                 kBudget);
        CHECK(bounded, "16-bit PNG stays within the Wuffs decode budget, never unbounded");
#else
        // stb's per-decode byte budget refuses it before the ~128 MB 16-bit
        // intermediate forms.
        CHECK(decoded.empty(),
              "decode_image rejects a 16-bit PNG that would inflate past the budget");
#endif
      } else {
        std::printf("  (skip: budget-bomb asset not present)\n");
        std::fflush(stdout);
      }
    }
#endif
  }

  srv.stop();
  serve.join();
  fs::remove_all(base);
  std::printf("webtest: %s (%d failure%s)\n", failures ? "FAILED" : "passed", failures,
              failures == 1 ? "" : "s");
  return failures ? 1 : 0;
}
