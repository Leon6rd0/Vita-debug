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

#include <gxm/functions.h>
#include <renderer/transfer_rows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
using Image = SceGxmTransferImage;
using Type = SceGxmTransferType;
constexpr auto linear = SCE_GXM_TRANSFER_LINEAR;
constexpr auto tiled = SCE_GXM_TRANSFER_TILED;
constexpr auto none = SCE_GXM_TRANSFER_COLORKEY_NONE;
constexpr auto rgb = SCE_GXM_TRANSFER_FORMAT_U8U8U8_BGR;
constexpr auto rgba = SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR;
constexpr uint32_t source = MiB(1);
constexpr uint32_t destination = MiB(8);
constexpr uint32_t capacity = MiB(16);
MemState mem;
std::mt19937 rng(0x5633544b);

void check(bool passed, int line) {
    if (!passed) {
        std::fprintf(stderr, "Transfer test failed at line %d\n", line);
        std::abort();
    }
}

#define CHECK(condition) check((condition), __LINE__)

// Pixel-addressed reference including origins, inter-row padding and guard bytes.
static void compare(const Image &s, const Image &d, Type layout) {
    const uint32_t bpp = gxm::get_bits_per_pixel(s.format);
    const uint32_t bytes = bpp / 8;
    // Source and destination alternate, so restore nonuniform source data.
    auto *input = mem.memory.get() + s.address.address();
    const size_t input_size = size_t(s.height + s.y) * s.stride;
    CHECK(input + input_size <= mem.memory.get() + capacity);
    for (size_t i = 0; i < input_size; ++i)
        input[i] = static_cast<uint8_t>((i * 31) ^ (i >> 8) ^ (i >> 16));
    const auto size = size_t(d.height + d.y) * d.stride + 128;
    auto *target = mem.memory.get() + d.address.address() - 64;
    CHECK(target + size <= mem.memory.get() + capacity);
    std::memset(target, 0x5a, size);
    std::vector<uint8_t> expected(size, 0x5a);
    const auto offset = [&](const Image &img, uint32_t dx, uint32_t dy) {
        const uint32_t x = img.x + dx;
        const uint32_t y = img.y + dy;
        if (layout == linear)
            return y * img.stride + x * bytes;
        const uint32_t tile = (y / 32) * (img.stride / bytes / 32) + x / 32;
        return (tile * 1024 + (y % 32) * 32 + x % 32) * bytes;
    };
    for (uint32_t dx = 0; dx < s.width; ++dx) {
        for (uint32_t dy = 0; dy < s.height; ++dy) {
            std::memcpy(expected.data() + 64 + offset(d, dx, dy),
                mem.memory.get() + s.address.address() + offset(s, dx, dy), bytes);
        }
    }
    CHECK(renderer::try_transfer_rows(mem, s, d, layout, layout, none, bpp));
    CHECK(!std::memcmp(target, expected.data(), size));
}

static void equivalence() {
    for (auto type : { linear, tiled }) {
        uint32_t side = type == linear ? 1 : 32;
        for (auto fmt : { SCE_GXM_TRANSFER_FORMAT_U8_R, SCE_GXM_TRANSFER_FORMAT_RAW16, rgb, rgba,
                 SCE_GXM_TRANSFER_FORMAT_RAW64, SCE_GXM_TRANSFER_FORMAT_RAW128 }) {
            uint32_t bytes = gxm::get_bits_per_pixel(fmt) / 8;
            for (int i = 0; i < 200; ++i) {
                const auto sample = [&](uint32_t max) -> uint32_t { return i == 0 ? 0 : rng() % max * side; };
                uint32_t w = side + sample(128 / side), h = side + sample(128 / side);
                const auto make = [&](uint32_t addr) {
                    uint32_t x = sample(3), y = sample(3);
                    return Image{ fmt, Ptr<void>(addr), x, y, w, h, int32_t((x + w + sample(4)) * bytes) };
                };
                Image s = make(source), d = make(destination);
                if (i & 1)
                    std::swap(s, d);
                compare(s, d, type);
            }
        }
    }
    std::puts("PASS 2400 scalar comparisons (6 pixel widths, 2 layouts, variable pitches, origins, guard bytes)");
}

static void reject() {
    const Image s{ rgb, Ptr<void>(source), 0, 0, 32, 32, 96 };
    const Image d{ rgb, Ptr<void>(destination), 0, 0, 32, 32, 96 };
    const auto before = std::vector<uint8_t>(mem.memory.get(), mem.memory.get() + capacity);
    int rejected = 0;
    auto no = [&](const Image &a, const Image &b, Type l = linear, Type r = linear, SceGxmTransferColorKeyMode k = none, uint32_t bits = 24) {
        CHECK(!renderer::try_transfer_rows(mem, a, b, l, r, k, bits));
        ++rejected;
    };
    no(s, d, linear, tiled);
    no(s, d, tiled, linear);
    no(s, d, SCE_GXM_TRANSFER_SWIZZLED, SCE_GXM_TRANSFER_SWIZZLED);
    no(s, d, linear, linear, SCE_GXM_TRANSFER_COLORKEY_PASS);
    no(s, d, tiled, tiled, SCE_GXM_TRANSFER_COLORKEY_REJECT);
    no(s, d, linear, linear, none, 0);
    no(s, d, linear, linear, none, 12);
    no(s, s);
    Image q = d;
    q.format = rgba;
    no(s, q);
    q = d;
    q.address = source + 3071;
    no(s, q);
    q = d;
    q.address = UINT32_MAX - 200;
    no(s, q);
    q = d;
    q.address = 0u;
    no(s, q);
    q = d;
    q.address = capacity - 100;
    no(s, q);
    q = d;
    q.width = 31;
    no(s, q);
    q = d;
    q.height = 31;
    no(s, q);
    q = d;
    q.x = UINT32_MAX;
    no(s, q);
    q = d;
    q.y = UINT32_MAX;
    no(q, s);
    q = d;
    q.stride = INT32_MAX - 1;
    q.y = UINT32_MAX;
    no(s, q);
    q = d;
    q.stride = 192;
    q.x = 1;
    no(s, q, tiled, tiled);
    q = d;
    q.y = 1;
    no(s, q, tiled, tiled);
    q = d;
    q.stride = 99;
    no(s, q, tiled, tiled);
    for (int pitch : { -96, 0, 3, 95, 97, 98 }) {
        q = d;
        q.stride = pitch;
        no(s, q);
        no(q, s);
    }
    for (unsigned n : { 0u, 31u, UINT32_MAX }) {
        Image a = s, b = d;
        a.height = b.height = n;
        no(a, b, tiled, tiled);
        a = s;
        b = d;
        a.width = b.width = n;
        no(a, b, tiled, tiled);
    }
    // A page-table-backed copy must fall back without consulting the mapping.
    mem.use_page_table = true;
    no(s, d);
    no(s, d, tiled, tiled);
    CHECK(!std::memcmp(mem.memory.get(), before.data(), capacity));
    mem.use_page_table = false;
    q = d;
    q.address = source + 3072;
    CHECK(renderer::try_transfer_rows(mem, s, q, tiled, tiled, none, 24));
    CHECK(!std::memcmp(s.address.get(mem), q.address.get(mem), 3072));
    std::printf("PASS %d rejected without writes; adjacent spans accepted\n", rejected);
}

} // namespace

int main(int argc, char **argv) {
    const bool enabled = argc == 2 && std::string_view(argv[1]) == "--enabled";
    CHECK(renderer::bulk_transfer_enabled() == enabled);
    mem.memory = Memory(new uint8_t[capacity], [](uint8_t *p) { delete[] p; });
    mem.allocator = BitmapAllocator((1ULL << 32) / 4096);
    CHECK(mem.allocator.allocate_at(1, capacity / 4096 - 1) == 0);
    for (uint32_t i = 0; i < capacity; ++i)
        mem.memory[i] = uint8_t(rng());
    equivalence();
    reject();
    return 0;
}
