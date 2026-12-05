/* Native region construction moved from Kauai region_native_win.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "region_gdi.h"
#include <windows.h>

typedef struct GdiRegionRectangles
{
    RECT *rows;
    size_t count, capacity;
} GdiRegionRectangles;

static int collect_rectangle(void *context, const MMPixelRect *rectangle)
{
    GdiRegionRectangles *list = context;
    RECT *out;
    if (list->count == list->capacity)
        return 0;
    out = &list->rows[list->count++];
    out->left = rectangle->left;
    out->top = rectangle->top;
    out->right = rectangle->right;
    out->bottom = rectangle->bottom;
    return 1;
}

void *mm_gdi_region_create(const MMRegion *region, const MMStorageAllocator *allocator)
{
    MMCollectionStorage storage;
    GdiRegionRectangles list = {0};
    const MMPixelRect *bounds = &region->bounds;
    RGNDATA *data;
    HRGN handle = NULL;
    MMU32 bytes;

    list.capacity = mm_region_rectangle_capacity(region);
    if (list.capacity > (MM_STORAGE_LIMIT - 1 - sizeof(RGNDATAHEADER)) / sizeof(RECT))
        return NULL;
    bytes = (MMU32)(sizeof(RGNDATAHEADER) + list.capacity * sizeof(RECT));
    if (mm_storage_init(&storage, allocator) != MM_STORAGE_OK ||
        mm_storage_resize_exact(&storage, 0, bytes, MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        return NULL;

    data = (RGNDATA *)storage.buffers[0].data;
    list.rows = (RECT *)data->Buffer;
    if (mm_region_visit_rectangles(region, bounds, collect_rectangle, &list))
    {
        data->rdh.dwSize = sizeof(RGNDATAHEADER);
        data->rdh.iType = RDH_RECTANGLES;
        data->rdh.nCount = (DWORD)list.count;
        data->rdh.nRgnSize = 0;
        data->rdh.rcBound.left = bounds->left;
        data->rdh.rcBound.top = bounds->top;
        data->rdh.rcBound.right = bounds->right;
        data->rdh.rcBound.bottom = bounds->bottom;
        bytes = (MMU32)(sizeof(RGNDATAHEADER) + list.count * sizeof(RECT));
        handle = ExtCreateRegion(NULL, bytes, data);
    }
    mm_storage_dispose(&storage);
    return handle;
}

static void release_region(void *handle)
{
    DeleteObject(handle);
}

void *mm_gdi_region_ensure(MMRegionNativeCache *cache, const MMRegion *region, const MMStorageAllocator *allocator)
{
    void *handle;
    if (cache->handle)
    {
        if (!cache->dx && !cache->dy)
            return cache->handle;
        if (OffsetRgn(cache->handle, cache->dx, cache->dy) != ERROR)
        {
            cache->dx = cache->dy = 0;
            return cache->handle;
        }
        mm_region_native_cache_clear(cache);
    }
    handle = mm_gdi_region_create(region, allocator);
    if (handle)
    {
        cache->handle = handle;
        cache->release = release_region;
        cache->dx = cache->dy = 0;
    }
    return handle;
}
