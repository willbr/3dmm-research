/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_CATALOG_H
#define MM_ENGINE_FONT_CATALOG_H
#include "types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFontCatalogFace
{
    const char *family;
    size_t family_length;
    MMI32 bitmap_pixels; /* Zero for outline faces. */
    int bold, italic;
} MMFontCatalogFace;

typedef struct MMFontCatalogSource
{
    const void *context;
    size_t count;
    /* Report a face in catalogue order. Family bytes must outlive the call
     * to the selection or enumeration function. */
    void (*face)(const void *, size_t index, MMFontCatalogFace *);
} MMFontCatalogSource;

/* Compare counted UTF-8 family names with ASCII case folding. Select the
 * lowest style and bitmap-size score, keeping the first face on a tie.
 * Failure leaves the selected index untouched. */
int mm_font_catalog_select(const MMFontCatalogSource *, const char *family, size_t length, MMI32 pixels,
                           int bold, int italic, size_t *selected);

/* Visit one representative per family in ASCII-folded order. Prefer the
 * least styled face, keeping the first face on a tie. Return zero on allocation
 * failure or if the visitor stops. */
int mm_font_catalog_families(const MMFontCatalogSource *, int include_bitmaps, int (*visit)(void *, size_t), void *);

#ifdef __cplusplus
}
#endif
#endif
