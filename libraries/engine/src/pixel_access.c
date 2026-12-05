/* Pixel access policy moved from Kauai graphics ports.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/pixel_access.h"
#include <string.h>

int mm_pixel_access_lock(MMPixelAccess *access)
{
    if (access->locks == 2147483647L)
        return 0;
    ++access->locks;
    return 1;
}

int mm_pixel_access_unlock(MMPixelAccess *access)
{
    if (!access->locks)
        return 0;
    --access->locks;
    return 1;
}

void mm_pixel_access_before_cpu(const MMPixelAccess *access, MMU32 epoch, int unconditional, MMPixelFlush flush)
{
    if (unconditional || access->draw_epoch == epoch)
        flush();
}

void mm_pixel_mirror_upload(const MMPixelBuffer *owner, void *mirror, MMPixelFlush flush)
{
    if (owner && owner->surface.pixels && mirror)
    {
        flush();
        memmove(mirror, owner->surface.pixels, owner->bytes);
    }
}

void mm_pixel_mirror_read(const MMPixelBuffer *owner, const void *mirror)
{
    if (owner && owner->surface.pixels && mirror)
        memmove(owner->surface.pixels, mirror, owner->bytes);
}

void mm_pixel_access_finish_draw(MMPixelAccess *access, MMU32 epoch, int unconditional,
                                 const MMPixelBuffer *owner, const void *mirror, MMPixelFlush flush)
{
    if (owner && owner->surface.pixels)
    {
        if (mirror)
        {
            flush();
            mm_pixel_mirror_read(owner, mirror);
        }
    }
    else if (unconditional)
        flush();
    else
        access->draw_epoch = epoch;
}
