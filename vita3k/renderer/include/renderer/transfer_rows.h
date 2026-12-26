// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

#include <renderer/gxm_types.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

namespace renderer {

inline bool bulk_transfer_enabled() {
    static const bool enabled = [] {
        const char *option = std::getenv("VITA3K_BULK_TRANSFER");
        return option && std::string_view(option) == "1";
    }();
    return enabled;
}

// Keep the same CPU callback and memory visibility as the pixel loop. One
// contiguous run is a pixel row, or a row of complete 32x32 GXM tiles.
inline bool try_transfer_rows(MemState &mem, const SceGxmTransferImage &src, const SceGxmTransferImage &dst,
    SceGxmTransferType src_type, SceGxmTransferType dst_type, SceGxmTransferColorKeyMode key, uint32_t bpp) {
    // External page mappings can change independently of the allocator lock.
    // Only bulk-copy ranges in the flat guest address space.
    if (mem.use_page_table || key != SCE_GXM_TRANSFER_COLORKEY_NONE || src.format != dst.format || src_type != dst_type
        || (src_type != SCE_GXM_TRANSFER_LINEAR && src_type != SCE_GXM_TRANSFER_TILED)
        || !src.width || !src.height || src.width != dst.width || src.height != dst.height
        || (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32 && bpp != 64 && bpp != 128))
        return false;

    const uint64_t bytes = bpp / 8;
    const uint64_t side = src_type == SCE_GXM_TRANSFER_TILED ? SCE_GXM_TILE_SIZEX : 1;
    const uint64_t rows = src.height / side;
    const uint64_t length = src.width * bytes * side;

    struct Span {
        uint64_t first, end, pitch;
    };
    const auto describe = [&](const SceGxmTransferImage &image, Span &span) {
        if (!image.address || image.stride <= 0 || image.stride % (side * bytes)
            || image.x % side || image.y % side || image.width % side || image.height % side)
            return false;

        const uint64_t stride = image.stride;
        if ((uint64_t(image.x) + image.width) * bytes > stride)
            return false;

        // With the row-width check, end <= (y + height) * stride, which
        // fits uint64_t even for maximum uint32_t coordinates and int32_t stride.
        const uint64_t first = image.y * stride + image.x * bytes * side;
        span.pitch = stride * side;
        const uint64_t end = first + (rows - 1) * span.pitch + length;
        const Address base = image.address.address();
        // is_valid_addr_range rounds the exclusive guest end up to a page.
        if (end > UINT32_MAX - base || base + end > UINT32_MAX - (KiB(4) - 1)
            || (end - 1) / bytes > INT32_MAX || !is_valid_addr_range(mem, base + first, base + end))
            return false;

        span.first = base + first;
        span.end = base + end;
        return true;
    };

    Span from, to;
    {
        // Inspect the allocation bitmap under its lock. Never hold the lock
        // while touching protected pages, which can invoke memory callbacks.
        std::lock_guard lock(mem.generation_mutex);
        if (!describe(src, from) || !describe(dst, to) || (from.first < to.end && to.first < from.end))
            return false;
    }

    const auto *source = mem.memory.get() + from.first;
    auto *target = mem.memory.get() + to.first;
    if (from.pitch == length && to.pitch == length) {
        std::memcpy(target, source, rows * length);
    } else {
        for (uint64_t row = 0; row < rows; ++row)
            std::memcpy(target + row * to.pitch, source + row * from.pitch, length);
    }
    return true;
}

} // namespace renderer
