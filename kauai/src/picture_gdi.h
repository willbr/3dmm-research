/* Licensed under the MIT License. */
#ifndef KAUAI_PICTURE_GDI_H
#define KAUAI_PICTURE_GDI_H
#include "mm/pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Begin an enhanced metafile recording with the legacy bounds marker. */
void *mm_gdi_metafile_begin(const MMPixelRect *bounds);
/* Close the recording DC and return a picture owned by the caller. */
void *mm_gdi_metafile_finish(void *recording);
void mm_gdi_metafile_discard(void *recording);
void mm_gdi_metafile_release(void *picture);

/* Return whether the DC state was saved and playback attempted. Restore
 * the saved state even if the driver rejects playback. */
int mm_gdi_metafile_play(void *dc, void *picture, const MMPixelRect *destination);

#ifdef __cplusplus
}
#endif
#endif
