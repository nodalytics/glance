// Wuffs colour-PNG decode backend (GLANCE_WUFFS, on by default).
//
// Google Wuffs is a single-file library that decodes PNG with a bounds-checked,
// memory-safe core. On the untrusted /capture + /recognize-card path that is a
// double win over stb_image: it is typically faster for PNG AND it removes the
// memory-safety risk class that the stb path mitigates with a signature check,
// dimension caps, a per-decode allocation budget and a try/catch backstop. Here
// we only cap the output dimensions; Wuffs bounds its own allocations.
//
// The whole library implementation (base + zlib stack + PNG + the C++ `aux`
// image helper) is emitted in THIS translation unit only, via the WUFFS_CONFIG
// module macros below, so every other glance TU just links the symbols. The
// amalgamated source is fetched and pinned in glance/CMakeLists.txt and added
// as a SYSTEM include; the diagnostic push/pop is belt-and-suspenders for the
// -Wall/-Wextra this TU is otherwise compiled with.

#include "image_io_backend.h"

#ifdef GLANCE_WUFFS

#include <cstddef>
#include <cstdint>
#include <new>

#include <opencv2/core.hpp>

#define WUFFS_IMPLEMENTATION
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__AUX__BASE
#define WUFFS_CONFIG__MODULE__AUX__IMAGE
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__ADLER32
#define WUFFS_CONFIG__MODULE__CRC32
#define WUFFS_CONFIG__MODULE__DEFLATE
#define WUFFS_CONFIG__MODULE__PNG
#define WUFFS_CONFIG__MODULE__ZLIB

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif
#include "wuffs-v0.3.c"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace glance::detail {
namespace {

constexpr uint32_t kMaxDim = 4096;                           // mirrors image_io.cpp's kMaxImageDim
constexpr uint64_t kMaxImagePixels = 16ull * 1024 * 1024;    // mirrors image_io.cpp's kMaxImagePixels
constexpr uint64_t kDecodeByteBudget = 96ull * 1024 * 1024;  // mirrors kStbDecodeByteBudget

// Force a packed 24-bit BGR (colour) or 8-bit Y (gray) output (so the decoded
// plane maps straight onto a cv::Mat), AND cap peak memory to the same
// per-decode budget the stb path enforces. Wuffs already bounds dimensions via
// DecodeImageArgMaxInclDimension; the AllocPixbuf/AllocWorkbuf overrides add the
// explicit byte ceiling, so no crafted PNG can drive the decode past the budget
// on the untrusted /capture boundary (defence in depth, matching decode_stb).
class BudgetedPixfmtCallbacks : public wuffs_aux::DecodeImageCallbacks {
 public:
  explicit BudgetedPixfmtCallbacks(bool color) : color_(color) {}

  wuffs_base__pixel_format SelectPixfmt(const wuffs_base__image_config&) override {
    return wuffs_base__make_pixel_format(color_ ? WUFFS_BASE__PIXEL_FORMAT__BGR
                                                 : WUFFS_BASE__PIXEL_FORMAT__Y);
  }

  // Refuse the pixel buffer before allocating it when the geometry is zero, over
  // the dimension/pixel caps, or would need more than the byte budget (4 bytes
  // per pixel is the worst case for the formats we request).
  AllocPixbufResult AllocPixbuf(const wuffs_base__image_config& image_config,
                                bool allow_uninitialized) override {
    const uint64_t w = image_config.pixcfg.width();
    const uint64_t h = image_config.pixcfg.height();
    if (w == 0 || h == 0 || w > kMaxDim || h > kMaxDim || w * h > kMaxImagePixels ||
        w * h * 4 > kDecodeByteBudget)
      return AllocPixbufResult("glance: pixel buffer exceeds the decode budget");
    return wuffs_aux::DecodeImageCallbacks::AllocPixbuf(image_config, allow_uninitialized);
  }

  // Refuse a work buffer that cannot be satisfied within the budget. For PNG the
  // required size is small, so the default (max_incl) stays well under it.
  AllocWorkbufResult AllocWorkbuf(wuffs_base__range_ii_u64 len_range,
                                  bool allow_uninitialized) override {
    if (len_range.min_incl > kDecodeByteBudget)
      return AllocWorkbufResult("glance: work buffer exceeds the decode budget");
    return wuffs_aux::DecodeImageCallbacks::AllocWorkbuf(len_range, allow_uninitialized);
  }

 private:
  bool color_;
};

}  // namespace

cv::Mat decode_png_wuffs(const unsigned char* data, std::size_t size, bool color) {
  if (data == nullptr || size == 0) return {};

  // Wuffs' decode is itself bounds-checked, but the OpenCV wrap + clone() below
  // can still throw (bad_alloc on the clone, cv::Exception on a bad geometry).
  // This runs on the untrusted /capture path, so catch and degrade to an empty
  // Mat — exactly as decode_stb() does — rather than let it crash the thread.
  try {
    BudgetedPixfmtCallbacks callbacks(color);
    wuffs_aux::sync_io::MemoryInput input(data, size);
    wuffs_aux::DecodeImageResult res = wuffs_aux::DecodeImage(
        callbacks, input, wuffs_aux::DecodeImageArgQuirks::DefaultValue(),
        wuffs_aux::DecodeImageArgFlags::DefaultValue(),
        wuffs_aux::DecodeImageArgPixelBlend::DefaultValue(),
        wuffs_aux::DecodeImageArgBackgroundColor::DefaultValue(),
        wuffs_aux::DecodeImageArgMaxInclDimension(kMaxDim));
    if (!res.error_message.empty()) return {};

    const uint32_t w = res.pixbuf.pixcfg.width();
    const uint32_t h = res.pixbuf.pixcfg.height();
    if (w == 0 || h == 0 || w > kMaxDim || h > kMaxDim) return {};

    wuffs_base__table_u8 tab = res.pixbuf.plane(0);
    if (tab.ptr == nullptr) return {};

    const int type = color ? CV_8UC3 : CV_8UC1;
    // `view` wraps Wuffs' buffer (honouring its row stride); clone() copies into
    // a Mat that owns its pixels and outlives `res` freeing that buffer.
    const cv::Mat view(static_cast<int>(h), static_cast<int>(w), type, tab.ptr, tab.stride);
    return view.clone();
  } catch (const std::bad_alloc&) {
    return {};
  } catch (const cv::Exception&) {
    return {};
  }
}

}  // namespace glance::detail

#endif  // GLANCE_WUFFS
