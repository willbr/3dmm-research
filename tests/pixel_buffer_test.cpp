/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "pixel_buffer.h"
#include "mm/pixel_storage.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#if defined(_WINDOWS_) || defined(_INC_WINDOWS)
#error Pixel storage must not include native bitmap headers
#endif
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "Pixel buffer check failed at %d\n", __LINE__);                                       \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
int main()
{
    using namespace KauaiPixels;
    const auto baseline = PixelBuffers();
    const MMPixelRect bounds{-9, -4, 24, -1}, overflow{INT32_MIN, 0, INT32_MAX, 1};
    {
        MMPixelBuffer buffer{};
        CHECK(!buffer.surface.pixels && !buffer.surface.width && !buffer.surface.pitch && !buffer.bytes);
        struct Layout
        {
            int depth, pitch;
        } layouts[] = {{1, 8}, {4, 20}, {8, 36}, {16, 68}, {24, 100}, {32, 132}};
        for (auto layout : layouts)
        {
            CHECK(mm_pixel_buffer_init_rect(&buffer, &bounds, layout.depth, KauaiPixelBufferChanged));
            CHECK(buffer.surface.width == 33 && buffer.surface.height == 3 && buffer.surface.depth == layout.depth &&
                  buffer.surface.pitch == layout.pitch && buffer.bytes == std::size_t(layout.pitch * 3));
            const auto bytes = static_cast<unsigned char *>(buffer.surface.pixels);
            for (std::size_t i = 0; i < buffer.bytes; ++i)
                CHECK(bytes[i] == 0);
            CHECK(reinterpret_cast<std::uintptr_t>(bytes) % alignof(std::uint32_t) == 0);
            std::memset(bytes, 0x5A, buffer.bytes);
            for (auto invalid : {0, 2, 3, 12, 64})
                CHECK(!mm_pixel_buffer_init_rect(&buffer, &bounds, invalid, KauaiPixelBufferChanged) &&
                      buffer.surface.pixels == bytes && buffer.surface.pitch == layout.pitch);
            for (const auto invalid : {MMPixelRect{0, 0, 0, 3}, MMPixelRect{0, 0, 33, -1}, overflow,
                                       MMPixelRect{0, 0, 1, INT32_MAX}})
                CHECK(!mm_pixel_buffer_init_rect(&buffer, &invalid, layout.depth, KauaiPixelBufferChanged));
            for (std::size_t i = 0; i < buffer.bytes; ++i)
                CHECK(bytes[i] == 0x5A);
            const auto stats = PixelBuffers();
            CHECK(stats.liveBuffers == baseline.liveBuffers + 1 &&
                  stats.liveBytes == baseline.liveBytes + buffer.bytes);
        }
        MMPixelBuffer independent{};
        const MMPixelRect small{7, 8, 10, 10};
        CHECK(mm_pixel_buffer_init_rect(&independent, &small, 8, KauaiPixelBufferChanged) &&
              independent.surface.pitch == 4 && independent.bytes == 8);
        CHECK(independent.surface.pixels != buffer.surface.pixels);
        std::memset(independent.surface.pixels, 7, independent.bytes);
        CHECK(static_cast<const unsigned char *>(buffer.surface.pixels)[0] == 0x5A);
        mm_pixel_buffer_reset_tracked(&independent, KauaiPixelBufferChanged);
        mm_pixel_buffer_reset_tracked(&independent, KauaiPixelBufferChanged);
        CHECK(!independent.surface.pixels && !independent.surface.depth && !independent.bytes);
        mm_pixel_buffer_reset_tracked(&buffer, KauaiPixelBufferChanged);
    }
    CHECK(PixelBuffers().liveBuffers == baseline.liveBuffers && PixelBuffers().liveBytes == baseline.liveBytes &&
          PixelBuffers().allocations == baseline.allocations + 7);
    std::puts("Portable pixel storage: packed layouts, row alignment, initialization, transactional failure and "
              "ownership passed.");
    return 0;
}
