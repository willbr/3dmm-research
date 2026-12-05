/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_PIXEL_BUFFER_H
#define KAUAI_PIXEL_BUFFER_H
#include <cstdint>
#include <cstddef>
namespace KauaiPixels
{
struct BufferStatistics
{
    std::uint64_t liveBuffers, liveBytes, allocations;
};
BufferStatistics PixelBuffers();
extern "C" void KauaiPixelBufferChanged(std::size_t previousBytes, std::size_t currentBytes);
} // namespace KauaiPixels
#endif
