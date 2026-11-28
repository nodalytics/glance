#pragma once

// Internal (non-installed) seam between decode_image() and its backends, so the
// benchmark can time each decoder directly and decode_image() can dispatch PNG
// to Wuffs when GLANCE_WUFFS is set. Not a public header: the detail namespace
// is glance-private and these are not part of the stable image_io.h surface.

#include <cstddef>

#include <opencv2/core.hpp>

namespace glance::detail {

// stb-backed decode of PNG or JPEG bytes. Assumes the caller has already
// validated the format signature; still bounds dimensions (header + decoded)
// and routes stb's allocations through the per-decode byte budget. Returns an
// empty Mat on any error. Defined in image_io.cpp.
cv::Mat decode_stb(const unsigned char* data, std::size_t size, bool color);

#ifdef GLANCE_WUFFS
// Wuffs-backed decode of PNG bytes (memory-safe; dimensions capped internally).
// Returns an empty Mat on any error, so decode_image() can fall back to stb.
// Defined in image_io_wuffs.cpp (only compiled when GLANCE_WUFFS is set).
cv::Mat decode_png_wuffs(const unsigned char* data, std::size_t size, bool color);
#endif

}  // namespace glance::detail
