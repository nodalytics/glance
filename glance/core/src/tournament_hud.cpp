#include "tournament_hud.h"

#include <cctype>
#include <regex>
#include <string>

namespace glance {

namespace {

// A number as a poker HUD writes it: optional '$', thousands separators, an
// optional decimal part ("$0.93", "2,500", "5"). Returns false when the string
// carries no digit.
bool parse_amount(const std::string& s, double& out) {
  std::string clean;
  for (char c : s) {
    if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') clean.push_back(c);
    // ',', '$' and spaces are separators and dropped.
  }
  if (clean.find_first_of("0123456789") == std::string::npos) return false;
  try {
    out = std::stod(clean);
  } catch (...) {
    return false;
  }
  return true;
}

std::optional<double> amount(const std::string& s) {
  double v;
  if (parse_amount(s, v)) return v;
  return std::nullopt;
}

const std::string* find(const std::map<std::string, std::string>& fields, const char* key) {
  auto it = fields.find(key);
  return it == fields.end() ? nullptr : &it->second;
}

}  // namespace

TournamentHud parse_tournament_hud(const std::map<std::string, std::string>& fields) {
  TournamentHud h;

  if (const std::string* b = find(fields, "blinds")) {
    static const std::regex blinds_re(R"((\d[\d,]*)\s*/\s*(\d[\d,]*))");
    std::smatch m;
    if (std::regex_search(*b, m, blinds_re)) {
      h.small_blind = amount(m[1].str());
      h.big_blind = amount(m[2].str());
    }
    static const std::regex ante_re(R"([Aa]nte\s*:?\s*(\d[\d,]*))");
    std::smatch am;
    if (std::regex_search(*b, am, ante_re)) h.ante = amount(am[1].str());
  }

  if (const std::string* p = find(fields, "position")) {
    static const std::regex pos_re(R"((\d+)\s*of\s*(\d+))");
    std::smatch m;
    if (std::regex_search(*p, m, pos_re)) {
      try {
        h.place = std::stoi(m[1].str());
        h.players_left = std::stoi(m[2].str());
      } catch (...) {
        h.place.reset();
        h.players_left.reset();
      }
    }
  }

  static const std::regex money_re(R"(\$?\s*(\d[\d,]*(?:\.\d+)?))");
  if (const std::string* fp = find(fields, "first_prize")) {
    std::smatch m;
    if (std::regex_search(*fp, m, money_re)) {
      if (auto v = amount(m[1].str())) h.payouts.push_back(*v);
    }
  }
  if (const std::string* pr = find(fields, "prize")) {
    std::smatch m;
    if (std::regex_search(*pr, m, money_re)) h.prize = amount(m[1].str());
  }
  if (const std::string* a = find(fields, "ante")) {
    std::smatch m;
    if (std::regex_search(*a, m, money_re)) h.ante = amount(m[1].str());
  }

  return h;
}

}  // namespace glance
