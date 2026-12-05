/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "sdl_surface.h"
#include <SDL3/SDL.h>
#include <cstdint>
#include <memory>
namespace KauaiSDL
{
int StorageOverlaps(const void *source, size_t sourceBytes, const void *target, size_t targetBytes)
{
    const auto from = reinterpret_cast<std::uintptr_t>(source);
    const auto to = reinterpret_cast<std::uintptr_t>(target);
    return (from <= to && to - from < sourceBytes) || (to < from && from - to < targetBytes);
}

int BlitPixels(const MMPixelImage *destination, const MMPixelImage *source, const MMPixelRect *sourceRect,
               const MMPixelRect *destinationRect, const MMPixelRect *clips, size_t clipCount)
{
    const auto &from = source->surface;
    const auto &to = destination->surface;
    MMI32 width, height, destinationWidth, destinationHeight;
    if ((from.depth != 8 && from.depth != 32) || (to.depth != 8 && to.depth != 32) ||
        !mm_pixel_image_valid(source) || !mm_pixel_image_valid(destination) ||
        (from.depth == 8 && source->colours != 256) || (to.depth == 8 && destination->colours != 256) ||
        !mm_pixel_rect_extent(sourceRect, &width, &height) || !width || !height ||
        !mm_pixel_rect_extent(destinationRect, &destinationWidth, &destinationHeight) ||
        width != destinationWidth || height != destinationHeight || sourceRect->left < 0 || sourceRect->top < 0 ||
        sourceRect->right > from.width || sourceRect->bottom > from.height || (from.depth == 32 && to.depth != 32))
        return false;
    if (StorageOverlaps(from.pixels, size_t(from.pitch) * from.height, to.pixels, size_t(to.pitch) * to.height))
        return false;
    if (to.depth == 8)
        for (int i = 0; i < 256; ++i)
            if (mm_pixel_rgb(source->palette + 4 * i) != mm_pixel_rgb(destination->palette + 4 * i))
                return false;
    const auto format = [](int depth) { return depth == 8 ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_ARGB8888; };
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    Surface input(SDL_CreateSurfaceFrom(from.width, from.height, format(from.depth), from.pixels, from.pitch),
                  SDL_DestroySurface);
    Surface output(SDL_CreateSurfaceFrom(to.width, to.height, format(to.depth), to.pixels, to.pitch),
                   SDL_DestroySurface);
    if (!input || !output || !SDL_SetSurfaceBlendMode(input.get(), SDL_BLENDMODE_NONE))
        return false;
    if (from.depth == 8)
    {
        std::unique_ptr<SDL_Palette, decltype(&SDL_DestroyPalette)> palette(SDL_CreatePalette(256), SDL_DestroyPalette);
        SDL_Color colors[256];
        for (int i = 0; i < 256; ++i)
        {
            const auto rgb = source->palette + 4 * i;
            colors[i] = {rgb[2], rgb[1], rgb[0], 0};
        }
        if (!palette || !SDL_SetPaletteColors(palette.get(), colors, 0, 256) ||
            !SDL_SetSurfacePalette(input.get(), palette.get()) ||
            (to.depth == 8 && !SDL_SetSurfacePalette(output.get(), palette.get())))
            return false;
    }
    const SDL_Rect src{sourceRect->left, sourceRect->top, width, height};
    const SDL_Rect dst{destinationRect->left, destinationRect->top, width, height};
    if (!clips)
        return SDL_BlitSurface(input.get(), &src, output.get(), &dst);
    for (std::size_t i = 0; i < clipCount; ++i)
    {
        const auto &r = clips[i];
        if (r.left >= r.right || r.top >= r.bottom)
            continue;
        const SDL_Rect clip{r.left, r.top, r.right - r.left, r.bottom - r.top};
        if (SDL_SetSurfaceClipRect(output.get(), &clip) && !SDL_BlitSurface(input.get(), &src, output.get(), &dst))
            return false;
    }
    return true;
}
} // namespace KauaiSDL
