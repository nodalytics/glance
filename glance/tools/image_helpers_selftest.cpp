#include "card_detector.h"
#include "preprocessing.h"
#include "reference_region.h"
#include <opencv2/imgproc.hpp>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <system_error>
int main() {
  int failures = 0;
  const auto check = [&](bool ok, const char* msg) { std::printf("%s: %s\n", ok ? "ok" : "FAIL", msg); failures += !ok; };
  using glance::ImagePreprocessor;
  cv::Mat image(60, 80, CV_8UC3);
  cv::RNG rng(42); rng.fill(image, cv::RNG::UNIFORM, 0, 256);
  const auto before = image.clone();
  const auto result = ImagePreprocessor::process(image);
  check(result.original.data != image.data && cv::norm(result.original, image, cv::NORM_INF) == 0, "independent original");
  check(result.denoised.size() == image.size() && result.denoised.type() == CV_8UC3, "denoise shape/type");
  check(result.enhanced.size() == image.size() && result.enhanced.type() == CV_8UC3, "enhanced shape/type");
  check(result.grayscale.size() == image.size() && result.grayscale.type() == CV_8UC1, "gray shape/type");
  cv::Mat expected; cv::cvtColor(result.enhanced, expected, cv::COLOR_BGR2GRAY);
  check(cv::norm(expected, result.grayscale, cv::NORM_INF) == 0, "gray pixels");
  check(cv::norm(before, image, cv::NORM_INF) == 0, "input unchanged");
  check(ImagePreprocessor::resize(image, 40).size() == cv::Size(40,30), "resize ratio");
  auto crop = glance::crop_reference_region(image, {160,120}, {21,21,20,20}, 3);
  check(crop.size() == cv::Size(14,14), "scaled padding and ties-to-even");
  check(cv::norm(crop, image(cv::Rect(8,8,14,14)), cv::NORM_INF) == 0, "crop pixels");
  check(glance::crop_reference_region(image, {80,60}, {0,0,10,10}, 3).size() == cv::Size(13,13), "boundary clipping");
  bool rejected = false; try { ImagePreprocessor::process({}); } catch (const std::invalid_argument&) { rejected = true; }
  check(rejected, "empty input rejected");
  rejected = false; try { glance::crop_reference_region(image, {80,60}, {100,100,5,5}); } catch (const std::invalid_argument&) { rejected = true; }
  check(rejected, "empty crop rejected");

  // --- card detector (card_detector.h) ---
  using glance::CardDetector;
  check(CardDetector::card_regions().size() == 7, "7 reference card regions");
  cv::Mat table(900, 1600, CV_8UC3, cv::Scalar(10, 20, 30));
  CardDetector det;  // padding 3
  auto cards = det.crop_cards(table);
  check(cards.size() == 7, "crop_cards returns 7 named crops");
  check(cards.count("board_1") && cards.count("board_5") && cards.count("hero_card_1") &&
            cards.count("hero_card_2"),
        "crop_cards has the board + hero keys");
  // board_1 = (545,380,646,523) -> 101x143, +3px padding each side at 1:1 scale.
  check(cards["board_1"].size() == cv::Size(107, 149), "board_1 crop size at 1:1 scale (box + padding)");
  // Scaled to half size: still 7 non-empty crops, all within the image.
  cv::Mat half(450, 800, CV_8UC3, cv::Scalar::all(50));
  auto scaled = det.crop_cards(half);
  bool all_ok = scaled.size() == 7;
  for (const auto& kv : scaled) all_ok = all_ok && !kv.second.empty() && kv.second.cols > 0 && kv.second.rows > 0;
  check(all_ok, "crop_cards scales to a smaller image (7 non-empty crops, in bounds)");
  rejected = false; try { det.crop_cards({}); } catch (const std::invalid_argument&) { rejected = true; }
  check(rejected, "crop_cards rejects an empty image");
  // save_cards writes one PNG per crop.
  const auto out_dir = std::filesystem::temp_directory_path() / "glance_carddetector_test";
  std::error_code ec; std::filesystem::remove_all(out_dir, ec);
  const int n = det.save_cards(cards, out_dir.string());
  check(n == 7 && std::filesystem::exists(out_dir / "board_1.png") &&
            std::filesystem::exists(out_dir / "hero_card_2.png"),
        "save_cards writes a PNG per crop");
  std::filesystem::remove_all(out_dir, ec);

  return failures ? 1 : 0;
}
