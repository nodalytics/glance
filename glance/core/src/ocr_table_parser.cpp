#include "ocr_table_parser.h"

#include <cctype>
#include <regex>

namespace glance {

namespace {

// Classify a stacks-grammar key for a seat. Returns the 0-based seat index and
// which field the key names; false when the key is not a per-seat field.
enum class SeatField { kStack, kBet, kName };

bool parse_seat_key(const std::string& key, int& seat_index, SeatField& field) {
  static const std::regex stack_re(R"(^p(\d+)$)");
  static const std::regex bet_re(R"(^p(\d+)_bet$)");
  static const std::regex name_re(R"(^p(\d+)_name$)");
  std::smatch m;
  if (std::regex_match(key, m, stack_re)) {
    field = SeatField::kStack;
  } else if (std::regex_match(key, m, bet_re)) {
    field = SeatField::kBet;
  } else if (std::regex_match(key, m, name_re)) {
    field = SeatField::kName;
  } else {
    return false;
  }
  const int n = std::stoi(m[1].str());
  if (n < 1) return false;
  seat_index = n - 1;  // p1 is the bot's own seat (index 0)
  return true;
}

bool accept_any(const std::string&) { return true; }

}  // namespace

bool word_center_in_rect(const OcrWord& w, const Rect& r) {
  const double cx = w.x + w.width / 2.0;
  const double cy = w.y + w.height / 2.0;
  return r.x1 <= cx && cx <= r.x2 && r.y1 <= cy && cy <= r.y2;
}

bool looks_like_amount(const std::string& text) { return parse_ocr_number_text(text).has_value(); }

bool looks_like_name(const std::string& text) {
  if (text.size() < 2 || text.size() > 24) return false;
  bool has_alpha = false;
  for (unsigned char uc : text) {
    const char c = static_cast<char>(uc);
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '_';
    if (!ok) return false;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) has_alpha = true;
  }
  return has_alpha;
}

std::optional<long long> parse_ocr_integer(const std::string& text) {
  std::string digits;
  for (unsigned char uc : text)
    if (uc >= '0' && uc <= '9') digits.push_back(static_cast<char>(uc));
  if (digits.empty()) return std::nullopt;
  try {
    return std::stoll(digits);
  } catch (const std::exception&) {
    return std::nullopt;  // overflow / out of range
  }
}

std::optional<OcrWord> find_in_region(const std::vector<OcrWord>& words, const Rect& region,
                                      const std::function<bool(const std::string&)>& predicate,
                                      double min_confidence) {
  const OcrWord* best = nullptr;
  for (const auto& w : words) {
    if (w.confidence < min_confidence) continue;
    if (!word_center_in_rect(w, region)) continue;
    if (predicate && !predicate(w.text)) continue;
    if (best == nullptr || w.confidence > best->confidence) best = &w;
  }
  if (best == nullptr) return std::nullopt;
  return *best;
}

std::map<std::string, OcrField> assign_words_to_regions(const std::vector<OcrWord>& words,
                                                        const std::vector<OcrRegion>& regions,
                                                        const OcrParseOptions& opts) {
  std::map<std::string, OcrField> out;
  for (const auto& region : regions) {
    OcrField field;
    if (auto w = find_in_region(words, region.area, accept_any, opts.min_confidence)) {
      field.found = true;
      field.text = w->text;
      field.confidence = w->confidence;
      field.number = parse_ocr_number_text(w->text);
    }
    out[region.key] = field;
  }
  return out;
}

Blinds parse_blinds(const std::vector<OcrWord>& words) {
  // A "<sb>/<bb>" token, either standing alone ("100/200") or inside a header
  // word ("Hold'em 100/200"); the digit groups may carry thousands commas.
  static const std::regex blinds_re(R"(([\d,]+)\s*/\s*([\d,]+))");
  for (const auto& w : words) {
    std::smatch m;
    if (std::regex_search(w.text, m, blinds_re)) {
      Blinds b;
      b.small_blind = parse_ocr_integer(m[1].str());
      b.big_blind = parse_ocr_integer(m[2].str());
      return b;
    }
  }
  return {};
}

OcrTableReadout parse_ocr_table(const std::vector<OcrWord>& words,
                                const std::vector<OcrRegion>& regions,
                                const OcrParseOptions& opts) {
  OcrTableReadout out;
  out.blinds = parse_blinds(words);

  for (const auto& region : regions) {
    int seat = -1;
    SeatField sf{};
    const bool is_seat = parse_seat_key(region.key, seat, sf);
    const bool is_name = is_seat && sf == SeatField::kName;

    // Name fields select a name-shaped word; every other field a numeric one.
    using Predicate = bool (*)(const std::string&);
    const Predicate predicate = is_name ? looks_like_name : looks_like_amount;
    auto word = find_in_region(words, region.area, predicate, opts.min_confidence);

    OcrField field;
    if (word) {
      field.found = true;
      field.text = word->text;
      field.confidence = word->confidence;
      if (!is_name) field.number = parse_ocr_number_text(word->text);
    }
    out.fields[region.key] = field;

    if (!word) continue;

    if (region.key == "pot") {
      out.pot = field.number;
    } else if (region.key == "call") {
      out.call = field.number;
    } else if (region.key == "raise") {
      out.raise = field.number;
    } else if (is_seat) {
      SeatReadout& s = out.seats[seat];
      switch (sf) {
        case SeatField::kStack:
          s.stack = field.number;
          s.stack_confidence = field.confidence;
          s.in_hand = true;
          break;
        case SeatField::kBet:
          s.bet = field.number;
          break;
        case SeatField::kName:
          s.name = field.text;
          s.name_confidence = field.confidence;
          s.in_hand = true;
          break;
      }
    }
  }
  return out;
}

}  // namespace glance
