/* Licensed under the MIT License. */
#ifndef KAUAI_STUDIO_FONT_HOST_H
#define KAUAI_STUDIO_FONT_HOST_H
#include "mm/font_face.h"
#include "mm/runtime_math.h"
#include "mm/string_table.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioFontProvider
{
    MM_STUDIO_FONT_NONE,
    MM_STUDIO_FONT_FREETYPE,
    MM_STUDIO_FONT_GDI
} MMStudioFontProvider;

typedef struct MMStudioFontStats
{
    MMRuntimeCounter portable, native, fallback, native_draws, native_measurements;
    MMRuntimeCounter native_bootstraps, portable_enumerations, native_enumerations;
} MMStudioFontStats;

MMStudioFontProvider mm_studio_font_provider(void);
const char *mm_studio_font_provider_name(void);
MMStudioFontStats mm_studio_font_stats(void);
void mm_studio_font_note_native_text(int measurement);
void mm_studio_font_note_enumeration(int portable);

/* Open from the installed portable catalogue regardless of the compatibility
 * override. Explicit catalogues do not update Studio's statistics. */
struct MMFileFontHost;
MMFontFace *mm_studio_font_open_file(const struct MMFileFontHost *, MMFontText family, MMI32 pixels,
                                      int bold, int italic, int underline);
MMFontFace *mm_studio_font_open(MMFontText family, MMI32 pixels, int bold, int italic, int underline);
int mm_studio_font_build_list(MMStringTable *, MMStringCompare, MMU32 *system_index);

/* Native Windows compatibility adapter. The source font is borrowed. */
MMFontFace *mm_studio_font_open_native(void *native_font);

#ifdef __cplusplus
}
#endif
#endif
