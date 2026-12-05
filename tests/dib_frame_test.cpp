/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "dib_frame.h"
#include "dib_frame_fixture.h"
#include "mm/dib_frame.h"
#include "pixel_canvas.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "kauai_core.h"
#undef size
#if defined(_WINDOWS_) || defined(_INC_WINDOWS)
#error DIB frame decoding must not import the Windows SDK
#endif
ASSERTNAME
void WarnProc(schar *, LegacyLong, schar *)
{
}
bool FAssertProc(schar *, LegacyLong, schar *, void *, LegacyLong)
{
    std::exit(1);
}
static void Check(bool value, int line)
{
    if (!value)
    {
        std::fprintf(stderr, "DIB frame failed at %d\n", line);
        std::exit(1);
    }
}
#define CHECK(value) Check(value, __LINE__)
int main()
{
    unsigned rejected = 0;
    for (int depth : {24, 32})
        for (bool bottomUp : {false, true})
        {
            auto bytes = MakeDib(7, 5, depth, bottomUp);
            const auto untouched = bytes;
            KauaiPixels::DibFrame frame;
            std::size_t extent = 3;
            CHECK(KauaiPixels::DibFrameBytes(bytes.data(), 40, extent) && extent == bytes.size());
            CHECK(frame.Read(bytes.data(), bytes.size()));
            const auto &surface = frame.Surface();
            CHECK(surface.width == 7 && surface.height == 5 && surface.pitch == 28 && frame.SourceDepth() == depth);
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 7; ++x)
                {
                    auto pixel = frame.Pixels() + y * surface.pitch + x * 4;
                    CHECK(pixel[0] == x * 13 + y * 7 && pixel[1] == static_cast<std::uint8_t>(x * 31 + y * 3) &&
                          pixel[2] == x * 5 + y * 19 && pixel[3] == (depth == 32 ? 0x91 : 0));
                }
            const auto storage = frame.Pixels();
            const std::vector<std::uint8_t> prior(storage, storage + frame.Bytes());
            const auto unchanged = [&] {
                return frame.Pixels() == storage && frame.Bytes() == prior.size() &&
                       !std::memcmp(frame.Pixels(), prior.data(), prior.size());
            };
            const RC bounds(0, 0, surface.width, surface.height);
            std::vector<std::uint8_t> drawn(prior.size(), 0xA5);
            CHECK(KauaiPixels::DrawDibFrame({drawn.data(), surface.width, surface.height, surface.pitch}, frame, bounds));
            CHECK(drawn == prior);
            drawn.assign(3 * 2 * 4, 0xA5);
            CHECK(KauaiPixels::DrawDibFrame({drawn.data(), 3, 2, 12}, frame, RC(0, 0, 3, 2)));
            const int xs24[] = {0, 3, 5}, xs32[] = {1, 3, 5};
            const int ys24[] = {1, 4}, ys32[] = {1, 3};
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 3; ++x)
                {
                    const auto source = prior.data() + (depth == 24 ? ys24[y] : ys32[y]) * surface.pitch +
                                        (depth == 24 ? xs24[x] : xs32[x]) * 4;
                    for (int byte = 0; byte < 4; ++byte)
                        CHECK(drawn[(y * 3 + x) * 4 + byte] == source[byte]);
                }
            std::vector<std::uint8_t> aviPixels(drawn.size(), 0xA5);
            MMDibDrawTarget avi{{aviPixels.data(), 3, 2, 12, 32}, {0, 0, 3, 2}, nullptr, nullptr, nullptr, nullptr};
            CHECK(!mm_dib_port_draw_avi(&avi, bytes.data(), MM_DIB_RGB_HEADER_BYTES - 1) && aviPixels[0] == 0xA5);
            if (bottomUp)
            {
                CHECK(mm_dib_port_draw_avi(&avi, bytes.data(), MM_DIB_RGB_HEADER_BYTES) && aviPixels == drawn);
                auto alias = bytes;
                avi.surface.pixels = alias.data() + MM_DIB_RGB_HEADER_BYTES;
                avi.overlaps = [](const void *source, size_t, const void *target, size_t) { return int(source == target); };
                CHECK(mm_dib_port_draw_avi(&avi, alias.data(), MM_DIB_RGB_HEADER_BYTES));
                CHECK(!std::memcmp(avi.surface.pixels, drawn.data(), drawn.size()));
            }
            else
                CHECK(!mm_dib_port_draw_avi(&avi, bytes.data(), MM_DIB_RGB_HEADER_BYTES) && aviPixels[0] == 0xA5);
            CHECK(!KauaiPixels::DrawDibFrame({surface.pixels, surface.width, surface.height, surface.pitch}, frame,
                                             bounds));
            CHECK(unchanged());
            for (std::size_t n = 0; n < bytes.size(); ++n)
            {
                CHECK(!frame.Read(bytes.data(), n) && unchanged() && surface.width == 7);
                ++rejected;
            }
            for (const auto &field : {std::pair<unsigned, std::uint32_t>{0, 108},
                                      {4, 0},
                                      {8, 0x80000000},
                                      {12, 0},
                                      {14, 16},
                                      {16, 1},
                                      {20, 1},
                                      {32, 1}})
            {
                auto bad = bytes;
                PutDib32(bad, field.first, field.second);
                CHECK(!frame.Read(bad.data(), bad.size()) && unchanged());
                extent = 3;
                CHECK(!KauaiPixels::DibFrameBytes(bad.data(), 40, extent) && extent == 3);
            }
            auto bad = bytes;
            PutDib32(bad, 4, INT32_MAX);
            CHECK(!frame.Read(bad.data(), bad.size()) && unchanged());
            CHECK(!frame.Read(nullptr, 100) && unchanged() && bytes == untouched);
        }
    const auto inner = MakeDib(2, 2, 32, false);
    auto outer = MakeDib(static_cast<int>(inner.size() / 4), 1, 32, false);
    std::memcpy(outer.data() + MM_DIB_RGB_HEADER_BYTES, inner.data(), inner.size());
    KauaiPixels::DibFrame nested;
    CHECK(nested.Read(outer.data(), outer.size()) && nested.Bytes() == inner.size());
    CHECK(nested.Read(nested.Pixels(), nested.Bytes()) && nested.Bytes() == inner.size() - MM_DIB_RGB_HEADER_BYTES);
    CHECK(nested.Surface().width == 2 && nested.Surface().height == 2 &&
          !std::memcmp(nested.Pixels(), inner.data() + MM_DIB_RGB_HEADER_BYTES, nested.Bytes()));
    std::printf("DIB frames: top/bottom orientation, BGR/BGRX pixels, padding, overflow and %u transactional "
                "truncation rejections passed.\n",
                rejected);
}
