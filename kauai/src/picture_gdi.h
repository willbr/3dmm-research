/* Licensed under the MIT License. */
#ifndef KAUAI_PICTURE_GDI_H
#define KAUAI_PICTURE_GDI_H
#include "mm/filename_value.h"
#include "mm/picture_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Begin an enhanced metafile recording with the legacy bounds marker. */
void *mm_gdi_metafile_begin(const MMPixelRect *bounds);
/* Close the recording DC and return a picture owned by the caller. */
void *mm_gdi_metafile_finish(void *recording);
void mm_gdi_metafile_discard(void *recording);
void mm_gdi_metafile_release(void *picture);

/* Return owned enhanced metafiles. An EMF path uses one-byte ANSI or
 * two-byte UTF-16 units. WMF conversion borrows the stream and allocator. */
void *mm_gdi_metafile_open_emf(const void *path, unsigned path_unit);
void *mm_gdi_metafile_open_wmf(const MMReadStream *, const MMStorageAllocator *);
enum { MM_GDI_METAFILE_WMF = 0x574d46, MM_GDI_METAFILE_EMF = 0x454d46 };
/* Open by registered filename type. The caller owns a returned picture. */
void *mm_gdi_metafile_open_file(MMFilenameValue *, const MMBlockFileServices *,
                                const MMStorageAllocator *, MMPixelRect *bounds);
/* This import host accepts MMFilenameValue paths and borrows the file
 * provider. C owns the WMF staging buffer and the captured payload. */
MMPictureImportHost mm_gdi_metafile_import_host(const MMBlockFileServices *);
void *mm_gdi_metafile_from_bits(const void *bytes, MMU32 length);
/* Pass a null buffer and zero capacity to query the native payload size. */
MMU32 mm_gdi_metafile_bits(void *picture, void *bytes, MMU32 capacity);
/* Convert the native frame to 72-dpi logical bounds. */
int mm_gdi_metafile_bounds(void *picture, MMPixelRect *bounds);

/* Return whether the DC state was saved and playback attempted. Restore
 * the saved state even if the driver rejects playback. */
int mm_gdi_metafile_play(void *dc, void *picture, const MMPixelRect *destination);

#ifdef __cplusplus
}
#endif
#endif
