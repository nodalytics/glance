// Unit tests for the ported OCR-text table parser (ocr_table_parser.h): the
// logic that turns OCR word boxes into table state. Pure logic over synthetic
// OcrWord inputs — no tesseract, no pixels — so it runs on every host (the CI
// end-to-end numeric path, which does need tesseract, lives in the selftest).
//
// Mirrors tools/slumbottest.cpp: a CHECK macro, synthetic cases, nonzero exit
// on failure. Covers: amount/name normalization, geometric word->region
// assignment (center-in-region, confidence gating, per-field predicate,
// highest-confidence wins), per-seat assembly with glance's seat indexing,
// the pot/blinds header, and the edge cases (missing boxes, garbage text).

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "ocr_table_parser.h"

using glance::Blinds;
using glance::looks_like_amount;
using glance::looks_like_name;
using glance::OcrField;
using glance::OcrParseOptions;
using glance::OcrRegion;
using glance::OcrTableReadout;
using glance::OcrWord;
using glance::Rect;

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

// A word whose bounding-box center sits at (cx, cy).
static OcrWord word_at(const std::string& text, double conf, int cx, int cy, int w = 24,
                       int h = 12) {
  OcrWord o;
  o.text = text;
  o.confidence = conf;
  o.x = cx - w / 2;
  o.y = cy - h / 2;
  o.width = w;
  o.height = h;
  return o;
}

static bool near(std::optional<double> v, double expected) {
  return v && std::fabs(*v - expected) < 1e-9;
}

int main() {
  // --- amount / integer normalization --------------------------------------
  std::printf("amount + integer normalization:\n");
  CHECK(looks_like_amount("243.50"), "243.50 is an amount");
  CHECK(looks_like_amount("$1,200"), "$1,200 is an amount");
  CHECK(looks_like_amount("1.200,50"), "1.200,50 is an amount");
  CHECK(looks_like_amount("1200B"), "1200B (bounty tag) is an amount");
  CHECK(!looks_like_amount("-5"), "a minus sign is not an amount");
  CHECK(!looks_like_amount("abc"), "letters are not an amount");
  CHECK(!looks_like_amount(""), "empty text is not an amount");
  CHECK(glance::parse_ocr_integer("1,200") == std::optional<long long>(1200),
        "parse_ocr_integer strips the thousands comma: 1,200 -> 1200");
  CHECK(glance::parse_ocr_integer("Pot: 940") == std::optional<long long>(940),
        "parse_ocr_integer digs the integer out of a label");
  CHECK(!glance::parse_ocr_integer("none").has_value(), "parse_ocr_integer on non-numeric -> none");

  // --- name predicate -------------------------------------------------------
  std::printf("name predicate:\n");
  CHECK(looks_like_name("Alice"), "Alice is a name");
  CHECK(looks_like_name("player_01"), "player_01 is a name");
  CHECK(!looks_like_name("a"), "one character is too short for a name");
  CHECK(!looks_like_name("123"), "digits-only is not a name (no letter)");
  CHECK(!looks_like_name("has space"), "a space disqualifies a name");
  CHECK(!looks_like_name(std::string(25, 'x')), "25 characters is too long for a name");

  // --- geometry: center in region ------------------------------------------
  std::printf("geometry:\n");
  const Rect box{0, 0, 100, 100};
  CHECK(glance::word_center_in_rect(word_at("x", 1.0, 50, 50), box), "a centered word is inside");
  CHECK(!glance::word_center_in_rect(word_at("x", 1.0, 250, 250), box), "a far word is outside");
  CHECK(glance::word_center_in_rect(word_at("x", 1.0, 100, 100), box),
        "the region boundary is inclusive");

  // --- find_in_region: confidence gate, predicate, best-of ------------------
  std::printf("find_in_region:\n");
  {
    std::vector<OcrWord> words = {
        word_at("111", 0.60, 50, 50),   // numeric, low confidence
        word_at("222", 0.90, 50, 50),   // numeric, high confidence
        word_at("Hero", 0.99, 50, 50),  // highest confidence, but a name
        word_at("999", 0.95, 500, 50),  // numeric, but outside the region
    };
    auto best = glance::find_in_region(words, box, looks_like_amount, 0.0);
    CHECK(best && best->text == "222",
          "picks the highest-confidence NUMERIC word inside, ignoring the name and the outsider");
    auto gated = glance::find_in_region(words, box, looks_like_amount, 0.80);
    CHECK(gated && gated->text == "222", "the 0.80 gate keeps 222 and drops the 0.60 read");
    auto all_gated = glance::find_in_region(words, box, looks_like_amount, 0.99);
    CHECK(!all_gated, "a gate above every numeric word's confidence finds nothing");
    auto name = glance::find_in_region(words, box, looks_like_name, 0.0);
    CHECK(name && name->text == "Hero", "with the name predicate the name word wins");
    CHECK(!glance::find_in_region({}, box, looks_like_amount, 0.0), "no words -> nothing found");
  }

  // --- assign_words_to_regions (generic, accept-any) ------------------------
  std::printf("assign_words_to_regions:\n");
  {
    std::vector<OcrRegion> regions = {{"a", {0, 0, 100, 100}}, {"b", {200, 0, 300, 100}}};
    std::vector<OcrWord> words = {word_at("50", 0.9, 50, 50), word_at("oops", 0.9, 250, 50)};
    auto f = glance::assign_words_to_regions(words, regions);
    CHECK(f["a"].found && near(f["a"].number, 50.0), "region a resolves to its numeric word 50");
    CHECK(f["b"].found && f["b"].text == "oops" && !f["b"].number,
          "region b keeps the non-numeric word's text with no number");
  }

  // --- parse_ocr_table: full per-seat / header assembly ---------------------
  std::printf("parse_ocr_table (full assembly):\n");
  {
    std::vector<OcrRegion> regions = {
        {"pot", {400, 0, 560, 40}},   {"call", {400, 60, 560, 100}}, {"raise", {400, 120, 560, 160}},
        {"p1", {0, 300, 120, 340}},   {"p1_bet", {0, 260, 120, 300}}, {"p2", {600, 300, 720, 340}},
        {"p2_name", {600, 260, 720, 300}},
    };
    std::vector<OcrWord> words = {
        word_at("$1,240.50", 0.95, 480, 20),  // pot
        word_at("20", 0.93, 480, 80),         // call
        word_at("60", 0.90, 480, 140),        // raise
        word_at("1500", 0.92, 60, 320),       // p1 stack (seat 0, the bot)
        word_at("75", 0.88, 60, 280),         // p1 bet
        word_at("980", 0.91, 660, 320),       // p2 stack (seat 1)
        word_at("Villain", 0.87, 660, 280),   // p2 name (seat 1)
        word_at("x", 0.10, 9000, 9000),       // noise, in no region
    };
    OcrTableReadout r = glance::parse_ocr_table(words, regions);
    CHECK(near(r.pot, 1240.5), "pot region -> 1240.5");
    CHECK(near(r.call, 20.0) && near(r.raise, 60.0), "call/raise regions resolve");
    CHECK(near(r.seats[0].stack, 1500.0) && r.seats[0].in_hand, "p1 -> seat 0 stack 1500, in hand");
    CHECK(near(r.seats[0].bet, 75.0), "p1_bet -> seat 0 bet 75");
    CHECK(near(r.seats[1].stack, 980.0), "p2 -> seat 1 stack 980");
    CHECK(r.seats[1].name == std::optional<std::string>("Villain") && r.seats[1].in_hand,
          "p2_name -> seat 1 name Villain, in hand");
    CHECK(r.fields.count("pot") == 1 && r.fields["pot"].confidence > 0.9,
          "the raw fields map carries every region");
  }

  // --- header: blinds -------------------------------------------------------
  std::printf("header blinds:\n");
  {
    Blinds b = glance::parse_blinds({word_at("100/200", 0.9, 10, 10)});
    CHECK(b.small_blind == std::optional<long long>(100) && b.big_blind == std::optional<long long>(200),
          "a lone 100/200 token -> 100 / 200");
    Blinds b2 = glance::parse_blinds({word_at("Hold'em", 0.9, 10, 10), word_at("50/100", 0.9, 40, 10)});
    CHECK(b2.small_blind == std::optional<long long>(50) && b2.big_blind == std::optional<long long>(100),
          "blinds found among header words");
    Blinds b3 = glance::parse_blinds({word_at("1,000/2,000", 0.9, 10, 10)});
    CHECK(b3.small_blind == std::optional<long long>(1000) &&
              b3.big_blind == std::optional<long long>(2000),
          "blinds carry thousands commas: 1,000/2,000");
    Blinds none = glance::parse_blinds({word_at("nothing", 0.9, 10, 10)});
    CHECK(!none.small_blind && !none.big_blind, "no blind token -> no blinds");
  }

  // --- edge cases -----------------------------------------------------------
  std::printf("edge cases:\n");
  {
    std::vector<OcrRegion> regions = {{"pot", {0, 0, 100, 100}}, {"p1", {0, 200, 100, 300}}};
    // Missing box: a word for p1 only; the pot region stays empty.
    OcrTableReadout miss = glance::parse_ocr_table({word_at("500", 0.9, 50, 250)}, regions);
    CHECK(!miss.pot && !miss.fields["pot"].found, "a region with no word -> field not found, pot none");
    CHECK(near(miss.seats[0].stack, 500.0), "the seat that did have a word still resolves");
    // Garbage text in a numeric region is rejected (not misread as a number).
    OcrTableReadout junk = glance::parse_ocr_table({word_at("@#!", 0.99, 50, 50)}, regions);
    CHECK(!junk.pot && !junk.fields["pot"].found,
          "garbage text in the pot region is rejected, not forced to a number");
    // A numeric-only token in a name region is not accepted as a name.
    OcrTableReadout nm =
        glance::parse_ocr_table({word_at("4321", 0.99, 50, 50)}, {{"p1_name", {0, 0, 100, 100}}});
    CHECK(!nm.seats[0].name && !nm.seats[0].in_hand, "digits-only is not accepted as a seat name");
    // No words at all.
    OcrTableReadout empty = glance::parse_ocr_table({}, regions);
    CHECK(!empty.pot && empty.seats.empty(), "no words -> empty readout");
    // Confidence gate drops a weak read end to end.
    OcrParseOptions strict;
    strict.min_confidence = 0.80;
    OcrTableReadout weak = glance::parse_ocr_table({word_at("700", 0.50, 50, 250)}, regions, strict);
    CHECK(!weak.seats.count(0), "a sub-threshold stack read is dropped under the confidence gate");
  }

  std::printf(failures ? "ocrtableparsertest: FAIL (%d)\n" : "ocrtableparsertest: PASS\n", failures);
  return failures ? 1 : 0;
}
