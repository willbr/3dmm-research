/* Licensed under the MIT License. */
#ifndef KAUAI_FONT_GDI_SELECTION_H
#define KAUAI_FONT_GDI_SELECTION_H
#include "mm/types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The style bits match the stored Kauai font styles. */
enum { MM_GDI_FONT_BOLD = 1, MM_GDI_FONT_ITALIC = 2, MM_GDI_FONT_UNDERLINE = 4 };

typedef struct MMGdiLogicalFont
{
    const void *attributes; /* Optional enumerated LOGFONT prefix. */
    const void *family;
    size_t length;
    unsigned unit; /* One-byte ANSI or native-endian UTF-16. */
    MMI32 pixels;
    MMU32 style;
    int fixed_pitch; /* Used with no enumerated attributes. */
} MMGdiLogicalFont;

/* Create a logical font. The caller owns the returned HFONT. */
void *mm_gdi_logical_font_open(const MMGdiLogicalFont *);

typedef struct MMGdiFontKey
{
    MMI32 family, pixels;
    MMU32 style;
} MMGdiFontKey;

typedef struct MMGdiFontSelection
{
    void *font, *previous;
    MMGdiFontKey key;
    int horizontal, vertical, aligned;
} MMGdiFontSelection;

/* Start with a zeroed selection. Install the System font on the supplied DC
 * and remember its previous font for borrowed-DC cleanup. */
void mm_gdi_font_selection_init(MMGdiFontSelection *, void *native_dc);

/* Reuse a matching HFONT and apply changed alignment. Create returns a new
 * owned HFONT and must not throw. A failed replacement keeps the old selection. */
int mm_gdi_font_selection_set(MMGdiFontSelection *, void *native_dc, const MMGdiFontKey *,
                              int horizontal, int vertical, void *context, void *(*create)(void *));

/* Release the cached font. A live DC is borrowed and keeps any font selected
 * by its owner. Pass null after closing an owned drawing context. */
void mm_gdi_font_selection_clear(MMGdiFontSelection *, void *borrowed_dc);

#ifdef __cplusplus
}
#endif
#endif
