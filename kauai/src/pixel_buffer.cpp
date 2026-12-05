/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "pixel_buffer.h"
#include <atomic>

namespace KauaiPixels
{
namespace
{
std::atomic<std::uint64_t> liveBuffers{0}, liveBytes{0}, allocations{0};
}
BufferStatistics PixelBuffers()
{
    return {liveBuffers.load(std::memory_order_relaxed), liveBytes.load(std::memory_order_relaxed),
            allocations.load(std::memory_order_relaxed)};
}
void KauaiPixelBufferChanged(std::size_t previousBytes, std::size_t currentBytes)
{
    if (currentBytes)
    {
        if (!previousBytes)
            liveBuffers.fetch_add(1, std::memory_order_relaxed);
        liveBytes.fetch_add(currentBytes, std::memory_order_relaxed);
        liveBytes.fetch_sub(previousBytes, std::memory_order_relaxed);
        allocations.fetch_add(1, std::memory_order_relaxed);
    }
    else if (previousBytes)
    {
        liveBuffers.fetch_sub(1, std::memory_order_relaxed);
        liveBytes.fetch_sub(previousBytes, std::memory_order_relaxed);
    }
}
} // namespace KauaiPixels
