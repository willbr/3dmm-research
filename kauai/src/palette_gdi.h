/* Licensed under the MIT License. */
#ifndef KAUAI_PALETTE_GDI_H
#define KAUAI_PALETTE_GDI_H
#include "mm/collection_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMGdiPalette
{
    void *logical, *identity;
    MMU32 generation;
    int device_indexed;
} MMGdiPalette;

typedef enum MMGdiPaletteResult
{
    MM_GDI_PALETTE_FAILED,
    MM_GDI_PALETTE_UNCHANGED,
    MM_GDI_PALETTE_CHANGED,
    MM_GDI_PALETTE_SHRINK_FAILED
} MMGdiPaletteResult;

int mm_gdi_palette_device_indexed(void *dc);
MMGdiPaletteResult mm_gdi_palette_set(MMGdiPalette *, void *dc, unsigned char colours[1024], size_t *count,
                                      const unsigned char *requested, size_t requested_count, MMU32 flags);
int mm_gdi_palette_ensure_identity(MMGdiPalette *, const MMStorageAllocator *);
int mm_gdi_palette_realize(void *dc, void *palette);
MMI32 mm_gdi_palette_window(void *window, void *palette, int invalidate);

typedef struct MMGdiPortPalette
{
    MMU32 generation;
    int map_indices, private_table;
} MMGdiPortPalette;

typedef struct MMGdiPaletteTarget
{
    void *dc;
    MMI32 depth;
    int pixel_backed, native_table;
    unsigned char *cpu_table;
} MMGdiPaletteTarget;

void mm_gdi_palette_sync(MMGdiPortPalette *, const MMGdiPaletteTarget *, const MMGdiPalette *,
                          const unsigned char *colours, size_t count);
void mm_gdi_palette_private(MMGdiPortPalette *, const MMGdiPaletteTarget *, const MMGdiPalette *,
                             const unsigned char *colours, size_t count);
void mm_gdi_palette_read_table(void *dc, MMI32 depth, unsigned char *colours);
/* Resolve a logical RGB or indexed word to its tagged native reference,
 * using the active BGR0 table if the DC cannot use a palette index. */
MMU32 mm_gdi_palette_colour(const MMGdiPalette *, const MMGdiPortPalette *, const unsigned char *colours,
                            size_t count, MMU32 logical_colour);
/* The tag is significant for monochrome comparison. Clear and invert
 * have no colour reference. */
unsigned char mm_gdi_palette_reference(const MMGdiPalette *, const MMGdiPortPalette *, const unsigned char *colours,
                                       size_t count, MMU32 logical_colour);

#ifdef __cplusplus
}
#endif
#endif
