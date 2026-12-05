/* Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_CATALOG_H
#define KAUAI_FONT_GDI_CATALOG_H
#include "mm/string_table.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The Windows LOGFONT fields before the family name. Both profiles use the
 * same prefix, and the string table stores the counted family separately. */
typedef struct MMGdiFontAttributes
{
    unsigned char bytes[5 * sizeof(MMI32) + 8];
} MMGdiFontAttributes;

/* Fill an empty dense staging table with native font names and attributes.
 * The table's unit width selects the ANSI or UTF-16 GDI entry points. Discard
 * the staging table on failure. The System index is written only on success. */
int mm_gdi_build_font_catalog(void *native_dc, MMStringTable *, MMU32 *system_index);

int mm_gdi_font_fixed_pitch(const MMGdiFontAttributes *);

#ifdef __cplusplus
}
#endif
#endif
