/* Kidspace bitmap policy converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_bitmap.h"
#include "mm/script_kidspace.h"
#include "mm/wide.h"

void mm_kidspace_bitmap_init(MMKidspaceBitmap *bitmap, MMResourceCache *cache, MMU32 type, MMU32 number,
                             MMResourceBlockReader reader)
{
    bitmap->cache = cache;
    bitmap->type = type;
    bitmap->number = number;
    bitmap->reader = reader;
    bitmap->streaming = 0;
    if (cache)
        mm_resource_cache_retain(cache);
}

void mm_kidspace_bitmap_dispose(MMKidspaceBitmap *bitmap)
{
    MMResourceCache *cache = bitmap->cache;
    if (!cache)
        return;
    if (bitmap->streaming && bitmap->type)
        mm_resource_cache_priority(cache, MM_RESOURCE_TOSS_PRIORITY, bitmap->type, bitmap->number, bitmap->reader, 0);
    bitmap->cache = NULL;
    mm_resource_cache_release(cache);
}

MMMaskedOwner *mm_kidspace_bitmap_fetch(const MMKidspaceBitmap *bitmap)
{
    return bitmap->cache ? mm_resource_cache_fetch_owned_chunk(bitmap->cache, bitmap->type, bitmap->number,
                                                               bitmap->reader, mm_masked_owner_services()) : NULL;
}

static void local_bounds(MMPixelRect *bounds)
{
    bounds->right = mm_signed_word((MMU32)bounds->right - (MMU32)bounds->left);
    bounds->bottom = mm_signed_word((MMU32)bounds->bottom - (MMU32)bounds->top);
    bounds->left = bounds->top = 0;
}

int mm_kidspace_bitmap_draw(const MMKidspaceBitmap *bitmap, MMKidspaceBitmapDraw draw, void *context)
{
    MMMaskedOwner *owner;
    MMPixelRect bounds;
    if (bitmap->type != MM_KIDSPACE_TAG_BITMAP)
        return 0;
    owner = mm_kidspace_bitmap_fetch(bitmap);
    if (!owner)
        return MM_KIDSPACE_BITMAP_MISSING;
    mm_masked_bounds(mm_masked_owner_bitmap(owner), mm_masked_native_big_endian(), &bounds);
    local_bounds(&bounds);
    draw(context, owner, &bounds);
    mm_masked_owner_release(owner);
    return 1;
}

int mm_kidspace_bitmap_hit(const MMKidspaceBitmap *bitmap, MMI32 x, MMI32 y)
{
    MMMaskedOwner *owner = mm_kidspace_bitmap_fetch(bitmap);
    const MMMaskedBitmap *pixels;
    MMPixelRect bounds;
    int hit, big;
    if (!owner)
        return MM_KIDSPACE_BITMAP_MISSING;
    pixels = mm_masked_owner_bitmap(owner);
    big = mm_masked_native_big_endian();
    mm_masked_bounds(pixels, big, &bounds);
    hit = mm_masked_hit(pixels, big, mm_signed_word((MMU32)x + (MMU32)bounds.left),
                        mm_signed_word((MMU32)y + (MMU32)bounds.top));
    mm_masked_owner_release(owner);
    return hit;
}

int mm_kidspace_bitmap_bounds(const MMKidspaceBitmap *bitmap, int content, MMPixelRect *out)
{
    MMMaskedOwner *owner = mm_kidspace_bitmap_fetch(bitmap);
    if (!owner)
    {
        out->left = out->top = out->right = out->bottom = 0;
        return MM_KIDSPACE_BITMAP_MISSING;
    }
    mm_masked_bounds(mm_masked_owner_bitmap(owner), mm_masked_native_big_endian(), out);
    if (content)
        local_bounds(out);
    mm_masked_owner_release(owner);
    return 1;
}
