/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_DIB_FRAME_H
#define KAUAI_DIB_FRAME_H
#include "mm/dib_frame.h"
#include <cstddef>
#include <cstdint>
namespace KauaiVideo
{
class AviMovie;
}
namespace KauaiPixels
{
// Standard 40-byte BI_RGB DIBs with 24-bit BGR or 32-bit BGRX pixels.
// Reads only the bounded header; returns the required contiguous DIB size.
// This also supports legacy decoder APIs which guarantee a complete DIB but
// do not return its byte count. Failure preserves requiredBytes.
bool DibFrameBytes(const void *header, std::size_t available, std::size_t &requiredBytes);
struct DibFrame
{
    DibFrame() = default;
    ~DibFrame() { Reset(); }
    DibFrame(const DibFrame &) = delete;
    DibFrame &operator=(const DibFrame &) = delete;

    // BGRX's unused byte is preserved. Rejects unsupported headers/compression,
    // overflow and truncation transactionally, without a graphics/device API.
    bool Read(const void *data, std::size_t bytes);
    void Reset() { mm_dib_frame_reset(&storage); }
    const MMDibFrame &CoreFrame() const { return storage; }
    const MMPixelSurface &Surface() const { return storage.buffer.surface; }
    const std::uint8_t *Pixels() const { return static_cast<const std::uint8_t *>(Surface().pixels); }
    std::size_t Bytes() const { return storage.buffer.bytes; }
    std::int32_t SourceDepth() const { return storage.source_depth; }

  private:
    friend class KauaiVideo::AviMovie;
    MMDibFrame storage{};
};
} // namespace KauaiPixels
#endif
