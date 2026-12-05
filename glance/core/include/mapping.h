#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace glance {

// A rectangle of pixels, used for both the crop origin and the search areas
// in a table mapping.
struct Rect {
  int x1 = 0;
  int y1 = 0;
  int x2 = 0;
  int y2 = 0;
  int width() const { return x2 - x1; }
  int height() const { return y2 - y1; }
};

// A table mapping: what to look for (template PNGs) and where to look for it
// (search areas relative to the table's top-left corner). JSON format:
//
//   {
//     "name": "acr-6max",
//     "crop": {"x": 1600, "y": 900},
//     "topleft": "templates/anchor.png",
//     "anchor_threshold": 0.01,
//     "template_threshold": 0.07,
//     "card_templates": ["cards/Ah.png", ..., "cards/covered.png"],
//     "cards": {"my1": [x1,y1,x2,y2], "board1": [..], "p3_hand1": [..]},
//     "buttons": {"call": {"template": "templates/call.png", "area": [.., .., .., ..]}},
//     "dealer": {"template": "templates/dealer.png", "areas": {"p1": [..], "p2": [..]}},
//     "stacks": {"p1": [..], "p1_bet": [..], "pot": [..], "call": [..], "raise": [..]},
//     "tournament": {"blinds": [..], "position": [..], "first_prize": [..]}
//   }
//
// All template paths are relative to the mapping file's directory.
//
// "cards" maps slot names to the fixed screen area where that card sits. Slot
// names starting with "my" (<n>) are the bot's own hole cards, "board<n>" the
// community cards, "p<n>_hand<m>" an opponent's hole cards. At scrape time
// every "card_templates" entry is tried against each slot's area and the
// first template that matches identifies the card (the template's file stem
// is the card id, e.g. "Ah"; "covered" means no card).
//
// "stacks" maps number fields to their screen areas. Keys: "pot", "call",
// "raise" and per-seat stacks/bets "p<n>" / "p<n>_bet" (p1 is the bot's own
// seat). Values are read with OCR. An optional per-seat "p<n>_name" area is
// read as text (the seat's player name) through the OCR table parser
// (core/ocr_table_parser.h), not as a number.
//
// "tournament" (optional) maps HUD text regions to the tournament / MTT fields
// Kestrel's structured connector reads. Unlike "stacks" these are OCR'd as whole
// lines, not single numbers, and parsed by parse_tournament_hud (tournament_hud.h).
// Recognized keys: "blinds" (a line/title holding "<sb> / <bb>" and optionally
// "ante <n>") -> small_blind, big_blind, ante; "position" ("<place> of <left>")
// -> place, players_left; "first_prize" (a $amount) -> payouts[0]; "prize" (our
// own $amount) -> prize; "ante" (a number) -> ante. Omitted fields stay unset.
//
// Optionally: "max_players" (default 6), and "dealer": {"template": path,
// "areas": {"p1": [..], ...}} to locate the button.
//
// "actions" (control, milestone M1) maps named click targets to existing
// geometry: "button:<name>" references a "buttons" entry, "stack:<key>" a
// "stacks" entry, both resolved to their centre at scrape time (the table's
// anchored origin makes the coordinate screen-absolute). Actions never carry
// their own rectangles — a target must exist in "buttons" or "stacks", which
// keeps the geometry in one place. Example:
//   "actions": { "call": "button:call", "fold": "button:fold",
//                "raise_bar": "stack:raise" }
//
// "window_title" (control, M2): the title substring of the platform window
// the server itself grabs/controls when no POST /capture stream feeds it.
//
// "card_vision" (optional): template-free card reading (core/card_vision.h)
// for slots where no "card_templates" entry matched — a new skin then needs
// a few suit/rank glyph PNGs instead of 52 card images:
//   "card_vision": { "suit_templates": "suits/",   // <suit>.png / <suit>_*.png
//                    "rank_templates": "ranks/",   // <rank>_*.png; omitted =
//                                                  //   built-in Hershey glyphs
//                    "profile": "simulator",       // or "calibration"
//                    "occupancy": true,            // skip empty slots
//                    "rank_floor": 0.80 }          // optional rank-acceptance
//                                                  //   overrides (also
//                                                  //   rank_threshold/
//                                                  //   rank_margin/
//                                                  //   rank_clear_margin):
//                                                  //   raise the floor so
//                                                  //   per-skin templates do
//                                                  //   not misread ambiguous
//                                                  //   (non-"occupied") slots.
// The card id produced is the same two-character form ("Th", "As").
class TableMapping {
 public:
  struct Dealer {
    std::string template_path;
    std::vector<std::pair<std::string, Rect>> areas;  // seat label ("p1") + area
  };
  bool load(const std::string& path);
  bool loaded() const { return loaded_; }
  std::string error() const { return error_; }
  const std::string& name() const { return name_; }
  const Rect& crop() const { return crop_; }
  const std::string& topleft_template_path() const { return topleft_template_path_; }
  const std::string& base_dir() const { return base_dir_; }
  double anchor_threshold() const { return anchor_threshold_; }
  double template_threshold() const { return template_threshold_; }
  int max_players() const { return max_players_; }
  const std::optional<Dealer>& dealer() const { return dealer_; }

  struct Button {
    std::string name;
    std::string template_path;
    Rect area;
  };

  struct CardSlot {
    std::string slot;  // "my1", "board3", "p2_hand1", ...
    Rect area;
  };

  struct CardTemplate {
    std::string id;  // file stem, e.g. "Ah", "2c", "covered"
    std::string path;
  };

  struct StackArea {
    std::string key;  // "pot", "call", "raise", "p1", "p1_bet", ...
    Rect area;
  };

  const std::vector<Button>& buttons() const { return buttons_; }
  const std::vector<CardSlot>& card_slots() const { return card_slots_; }
  const std::vector<CardTemplate>& card_templates() const { return card_templates_; }
  const std::vector<StackArea>& stacks() const { return stacks_; }
  // "tournament" maps HUD text regions (OCR'd as whole strings, not numbers)
  // to field names parse_tournament_hud() understands: "blinds", "position",
  // "first_prize", "prize", "ante". Empty when the table has no such HUD.
  const std::vector<StackArea>& tournament() const { return tournament_; }
  const std::vector<std::pair<std::string, std::string>>& actions() const { return actions_; }
  bool action_target(const std::string& name, std::string& out_target) const;
  const std::string& window_title() const { return window_title_; }

  struct CardVision {
    std::string suit_templates;  // relative to the mapping's directory
    std::string rank_templates;  // empty: synthesized templates
    std::string profile = "simulator";
    bool occupancy = true;
    // Optional rank-acceptance overrides (CardVisionConfig defaults otherwise).
    // Self-harvested per-skin templates read genuine cards at very high Dice, so
    // a mapping may raise the floor to reject weak matches on ambiguous
    // (non-"occupied") slots — e.g. an empty board seat — without losing reads.
    std::optional<double> rank_threshold;
    std::optional<double> rank_margin;
    std::optional<double> rank_floor;
    std::optional<double> rank_clear_margin;
  };
  const std::optional<CardVision>& card_vision() const { return card_vision_; }
  bool has_button(const std::string& name) const;

 private:
  std::string base_dir_;
  bool loaded_ = false;
  std::string error_;
  std::string name_;
  Rect crop_;
  std::string topleft_template_path_;
  double anchor_threshold_ = 0.01;
  double template_threshold_ = 0.07;
  int max_players_ = 6;
  std::string window_title_;
  std::vector<std::pair<std::string, std::string>> actions_;
  std::optional<Dealer> dealer_;
  std::optional<CardVision> card_vision_;
  std::vector<Button> buttons_;
  std::vector<CardSlot> card_slots_;
  std::vector<CardTemplate> card_templates_;
  std::vector<StackArea> stacks_;
  std::vector<StackArea> tournament_;
};

}  // namespace glance
