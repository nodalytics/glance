#pragma once

// OCR table parsing: turn a bag of recognized OCR words (text + bounding box +
// confidence) into table state — the header (pot, blinds), per-seat numbers
// (stack / bet / in-hand) and names, and generic named amounts.
//
// This is the port of the research prototype's OCR-text table parser
// (research/poker_apis/vision/text_parser.py, table_parser.py,
// player_parser.py, table_state_builder.py), adapted to glance's types and
// field grammar rather than translated line for line:
//
//   * The prototype ran one PaddleOCR pass over the whole screenshot and
//     assigned every returned word to a region by geometry. glance keeps that
//     geometric model here (center-in-region, highest-confidence word wins)
//     but the scraper feeds it words read per numeric region with tesseract,
//     which keeps the reliable per-region preprocessing while still routing
//     the assignment + normalization through this one shared, tested path.
//   * Regions are keyed with glance's "stacks" grammar (mapping.h):
//     "pot" / "call" / "raise", per-seat "p<n>" (stack) and "p<n>_bet",
//     plus "p<n>_name" for a seat's name. Seat <n> is 1-based in the key and
//     maps to glance's 0-based seat index (p1 -> seat 0, the bot).
//   * Amounts are normalized with the engine's own parse_ocr_number_text
//     (ocr.h): "$1,200" -> 1200, "1.200,50" -> 1200.5. The prototype's
//     ACR-specific "$ is required" rule is dropped so the logic generalizes.
//
// Everything here is pure: it takes OcrWords and region rectangles and
// returns values. It never calls tesseract, so it unit-tests with synthetic
// OcrWord inputs on every host (OCR-less ones included); the scraper's real
// end-to-end numeric path (CI, where tesseract is present) feeds it real
// words.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "mapping.h"  // Rect
#include "ocr.h"      // OcrWord, parse_ocr_number_text

namespace glance {

// A named rectangular region in table-window coordinates. The key follows the
// mapping's "stacks" grammar; free-form keys are kept in the readout's
// `fields` map untouched.
struct OcrRegion {
  std::string key;
  Rect area;
};

// Tuning for word -> region assignment (ported from find_in_region). Words
// below `min_confidence` are ignored; 0 keeps every word (the scraper's
// default, so a low-confidence synthetic/real read is never silently dropped).
struct OcrParseOptions {
  double min_confidence = 0.0;
};

// One resolved region: the best word found inside it and, when the text parses
// as a non-negative number, its value.
struct OcrField {
  bool found = false;
  std::string text;
  double confidence = 0.0;
  std::optional<double> number;  // parse_ocr_number_text(text)
};

// True when the word's bounding-box center lies within the rectangle
// (inclusive). Port of table_parser.center_of + is_inside.
bool word_center_in_rect(const OcrWord& w, const Rect& r);

// True when `text` parses as a non-negative amount (parse_ocr_number_text).
bool looks_like_amount(const std::string& text);
// True when `text` is a plausible player name: 2..24 chars, only
// [A-Za-z0-9_], and at least one letter. Port of text_parser._looks_like_name
// + table_parser's name_pattern.
bool looks_like_name(const std::string& text);

// Extract a non-negative integer from OCR text (keeps digits only; nullopt
// when there are none). Port of table_parser.parse_integer.
std::optional<long long> parse_ocr_integer(const std::string& text);

// The highest-confidence word whose center is inside `region`, that clears
// `min_confidence`, and that satisfies `predicate` (on its text). nullopt when
// none qualifies. Core of the geometric assignment (port of find_in_region).
std::optional<OcrWord> find_in_region(const std::vector<OcrWord>& words, const Rect& region,
                                      const std::function<bool(const std::string&)>& predicate,
                                      double min_confidence = 0.0);

// Assign each region its best matching word (any text accepted) and parse a
// number from it. Regions with no word inside come back as {found=false}.
std::map<std::string, OcrField> assign_words_to_regions(const std::vector<OcrWord>& words,
                                                        const std::vector<OcrRegion>& regions,
                                                        const OcrParseOptions& opts = {});

// Small/big blind read from a "<sb>/<bb>" token among the words (a lone
// "100/200" word, or a header word such as "Hold'em 100/200"). Port of
// parse_header, adapted to tesseract's word-level tokenization.
struct Blinds {
  std::optional<long long> small_blind;
  std::optional<long long> big_blind;
};
Blinds parse_blinds(const std::vector<OcrWord>& words);

// A single seat's OCR readout.
struct SeatReadout {
  std::optional<double> stack;
  std::optional<double> bet;
  std::optional<std::string> name;
  double stack_confidence = 0.0;
  double name_confidence = 0.0;
  bool in_hand = false;  // a stack or a name was read for the seat
};

// The whole table as the OCR words describe it, assembled over glance's field
// grammar and 0-based seat indexing. `fields` keeps every region's raw result
// for callers that want a key they do not special-case.
struct OcrTableReadout {
  std::optional<double> pot;
  std::optional<double> call;
  std::optional<double> raise;
  Blinds blinds;
  std::map<int, SeatReadout> seats;  // seat index -> readout
  std::map<std::string, OcrField> fields;
};

// Parse OCR words against the regions into a table readout. Numeric keys
// ("pot","call","raise","p<n>","p<n>_bet") take the best numeric word in their
// region; "p<n>_name" takes the best name-shaped word; blinds are scanned from
// all the words. Pure; no tesseract. Port of parse_table + parse_players.
OcrTableReadout parse_ocr_table(const std::vector<OcrWord>& words,
                                const std::vector<OcrRegion>& regions,
                                const OcrParseOptions& opts = {});

}  // namespace glance
