/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef KAUAI_SDL_SURFACE_H
#define KAUAI_SDL_SURFACE_H
#include "mm/pixel_port.h"
namespace KauaiSDL
{
// Exact, non-overlapping 8/32-bit transfers. Unsupported legacy conversions
// return false before writing so the caller can use Kauai's original policy.
int StorageOverlaps(const void *source, size_t sourceBytes, const void *target, size_t targetBytes);
int BlitPixels(const MMPixelImage *destination, const MMPixelImage *source, const MMPixelRect *sourceRect,
               const MMPixelRect *destinationRect, const MMPixelRect *clips = nullptr, size_t clipCount = 0);
} // namespace KauaiSDL
#endif
