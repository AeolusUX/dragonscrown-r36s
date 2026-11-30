// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <vector>
#include "gl.h"

namespace dcgxm {

// Read or create a disk cached ETC2 RGBA entry, then upload its blocks.
// `rgba` is tightly packed, linear RGBA8 at the requested output size.
bool upload_etc2_cache(uint32_t source_width, uint32_t source_height,
                       uint32_t width, uint32_t height, uint32_t mip_count,
                       uint64_t source_hash, bool srgb, bool source_has_alpha,
                       const std::function<void(std::vector<uint8_t> &)> &decode_rgba);

} // namespace dcgxm
