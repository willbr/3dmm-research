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

#ifdef __cplusplus
}
#endif
#endif
