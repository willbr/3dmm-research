/* Metafile operations moved from Kauai gfxwin.cpp and picwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "picture_gdi.h"
#include "mm/wide.h"
#include <windows.h>

static RECT native_rect(const MMPixelRect *rectangle)
{
    RECT rect;
    rect.left = rectangle->left;
    rect.top = rectangle->top;
    rect.right = rectangle->right;
    rect.bottom = rectangle->bottom;
    return rect;
}

void *mm_gdi_metafile_begin(const MMPixelRect *bounds)
{
    /* The recording frame is specified in hundredths of a millimetre.
     * Keep the original null frame and mark bounds in logical coordinates. */
    HDC recording = CreateEnhMetaFile(NULL, NULL, NULL, NULL);
    if (recording)
    {
        RECT rect = native_rect(bounds);
        rect.right = mm_signed_word((MMU32)bounds->right + 1U);
        rect.bottom = mm_signed_word((MMU32)bounds->bottom + 1U);
        FillRect(recording, &rect, (HBRUSH)GetStockObject(NULL_BRUSH));
    }
    return recording;
}

void *mm_gdi_metafile_finish(void *recording)
{
    return recording ? CloseEnhMetaFile((HDC)recording) : NULL;
}

void mm_gdi_metafile_discard(void *recording)
{
    mm_gdi_metafile_release(mm_gdi_metafile_finish(recording));
}

void mm_gdi_metafile_release(void *picture)
{
    if (picture)
        DeleteEnhMetaFile((HENHMETAFILE)picture);
}

int mm_gdi_metafile_play(void *native_dc, void *picture, const MMPixelRect *destination)
{
    HDC dc = (HDC)native_dc;
    RECT rect = native_rect(destination);
    int saved = SaveDC(dc);
    if (!saved)
        return 0;
    PlayEnhMetaFile(dc, (HENHMETAFILE)picture, &rect);
    RestoreDC(dc, saved);
    return 1;
}
