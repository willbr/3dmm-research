/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_FONT_LOCATIONS_H
#define MM_ENGINE_FILE_FONT_LOCATIONS_H
#include "file_font_host.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMOwnedFileFontLocations MMOwnedFileFontLocations;

/* Discover the platform's roots and System defaults. The view borrows all
 * paths and names from the returned owner. A null owner means allocation failed. */
MMOwnedFileFontLocations *mm_file_font_locations_default(void);
const MMFileFontLocations *mm_file_font_locations_get(const MMOwnedFileFontLocations *);
void mm_file_font_locations_destroy(MMOwnedFileFontLocations *);

#ifdef _WIN32
/* Read the fallback bitmap for a GDI-selected System face at its measured
 * cell height. The output stays intact if the family or source is unavailable. */
int mm_file_font_read_system_bitmap(const wchar_t *family, MMI32 cell_height, MMFontBytes *);
#endif

#ifdef __cplusplus
}
#endif
#endif
