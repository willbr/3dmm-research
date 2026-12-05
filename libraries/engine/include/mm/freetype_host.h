/* Licensed under the MIT License. */
#ifndef MM_FREETYPE_HOST_H
#define MM_FREETYPE_HOST_H
#include "file_font_host.h"
#include "freetype_face.h"
#include "string_table.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Configure a file catalogue using FreeType inspection and legacy metrics.
 * A failed replacement leaves the existing catalogue usable. */
int mm_freetype_host_configure(MMFileFontHost *, const MMFileFontLocations *);

/* Convert a counted host family name, select an installed source and open it
 * with legacy metrics. The caller owns the returned face. */
MMFreeTypeFace *mm_freetype_host_open(const MMFileFontHost *, const MMTextHost *, const MMFreeTypeText *family,
                                      MMI32 pixels, int bold, int italic);

#ifdef _WIN32
typedef struct MMFreeTypeGdiRequest
{
    const wchar_t *family;
    MMI32 height; /* GDI font description height. */
    MMFontCellMetrics cell;
    int bold, italic;
} MMFreeTypeGdiRequest;

/* Consume the reconstructed selected SFNT. A null SFNT requests the
 * System bitmap fallback. GDI's measured cell metrics override either face. */
MMFreeTypeFace *mm_freetype_open_gdi_selected(const MMFreeTypeGdiRequest *, MMFreeTypeData *sfnt);

/* Native Windows adapter. Borrow the HFONT for the open, then return an
 * independent FreeType face. Underline is optional and written on success. */
MMFreeTypeFace *mm_freetype_open_gdi_font(void *native_font, int *underline);
#endif

/* Fill an empty dense staging table with native names and 32-bit fixed-pitch
 * flags. Compare supplies the host's user collation. On failure, discard the
 * staging table. The System index is written only on success. */
int mm_freetype_host_font_list(const MMFileFontHost *, const MMTextHost *, MMStringTable *, MMStringCompare,
                                MMU32 *system_index);

/* Borrow the process-wide default catalogue. Location discovery can retry on
 * failure. A completed discovery with no usable System face has an empty
 * catalogue. The result remains valid until process exit. */
const MMFileFontHost *mm_studio_file_font_host(void);

#ifdef __cplusplus
}
#endif
#endif
