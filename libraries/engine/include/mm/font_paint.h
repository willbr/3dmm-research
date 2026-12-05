/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_PAINT_H
#define MM_ENGINE_FONT_PAINT_H
#include "font_metrics.h"
#include "glyph_bitmap.h"
#include "pixel_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_FONT_PAINT_TRANSPARENT, MM_FONT_PAINT_OPAQUE, MM_FONT_PAINT_INVERT };

typedef struct MMFontPaintMask
{
    MMGlyphBounds bounds; /* Relative to the glyph cell origin. */
    MMI32 pitch;
    const unsigned char *ink, *paper;
    size_t ink_bytes, paper_bytes;
} MMFontPaintMask;

MMFontPaintMask mm_font_mask_view(const MMFontMaskBuffer *);

/* Plan a top-down, tightly packed 32-bit GDI mask surface with space for
 * overhang around the advance and cell. The host attaches its bitmap pixels.
 * Failure leaves the surface and origin intact. */
int mm_font_gdi_mask_surface(MMI32 advance, MMI32 cell_height, MMPixelSurface *, MMI32 *origin);

typedef struct MMFontGdiMask
{
    void *context;
    int (*draw)(void *, int opaque);
    int (*allocate)(void *, size_t bytes, int opaque, MMGlyphPlanes *);
} MMFontGdiMask;

/* Clear and draw the BGRX scratch surface, then crop to nonzero RGB.
 * Opaque draws retain the first pass as ink and use the second pass for
 * paper and crop bounds. The allocator lends separate tight output planes.
 * An empty crop succeeds without allocation. Failure preserves the bounds.
 * Draw callbacks must finish writing pixels before returning. Callbacks must
 * not throw. */
int mm_font_gdi_raster_mask(const MMPixelSurface *, MMI32 origin, int opaque, const MMFontGdiMask *, MMGlyphBounds *);

typedef struct MMFontGdiPaint
{
    void *context;
    void *(*allocate)(void *, size_t count);
    int (*scratch)(void *, MMI32 width, MMI32 height, MMPixelSurface *);
    int (*draw)(void *, MMI32 x, MMI32 y, int opaque);
} MMFontGdiPaint;

/* Snapshot the clipped GDI text patch from the destination. The host lends
 * disjoint tightly packed XRGB32 scratch and output storage. After any
 * logical-rectangle inversion, draw paints and flushes the scratch bitmap.
 * The destination is read-only. Empty bounds succeed without callbacks.
 * Failure preserves the published rectangle. Callbacks must not throw. */
int mm_font_gdi_paint32(const MMPixelSurface *, const MMFontPlacement *, MMI32 cell_height, MMI32 leading,
                        int mode, const MMFontGdiPaint *, MMPixelRect *);

/* Compose the clipped patch against borrowed native-order XRGB32 pixels.
 * The allocator lends count contiguous output pixels disjoint from the
 * inputs. A zero paper count uses the glyph cell for opaque fills.
 * Empty output requires no allocation. Failure leaves out untouched. */
int mm_font_paint32(const MMPixelSurface *, const MMFontPlacement *, const MMFontPaintMask *,
                     MMU32 ink, int mode, MMU32 paper, void *, void *(*allocate)(void *, size_t count),
                     MMPixelRect *out);

typedef struct MMFontPaintImage
{
    const void *pixels; /* Tightly packed native-order XRGB32 words. */
    size_t count;
    MMI32 left, top, width, height;
} MMFontPaintImage;

typedef struct MMFontImageBuffer
{
    MMFontPaintImage view;
} MMFontImageBuffer;

/* Start with a zeroed or owned buffer. Allocation replaces it with a
 * writable patch of the requested size. Failure leaves the buffer intact. */
void *mm_font_image_allocate(void *, size_t count);
void mm_font_image_clear(MMFontImageBuffer *);
void mm_font_image_set_bounds(MMFontImageBuffer *, const MMPixelRect *);

/* Replace an owned output with a composed patch, or empty it on failure. */
int mm_font_paint32_owned(const MMPixelSurface *, const MMFontPlacement *, const MMFontMaskBuffer *,
                          MMU32 ink, int mode, MMU32 paper, MMFontImageBuffer *);

typedef struct MMFontPackedPaint
{
    void *context;
    int (*scratch)(void *, MMI32 width, MMI32 height, MMI32 depth, MMPixelSurface *);
    int (*paint)(void *, const MMPixelSurface *, MMFontPaintImage *);
} MMFontPackedPaint;

/* Paint against the XRGB32 view of a 16/24/32-bit surface, then publish the
 * returned patch through the optional clip and region. Scratch buffers and
 * the painted image must be separate from each other and the destination,
 * and remain live through the call. Callbacks must not throw. */
int mm_font_draw_packed(const MMPixelSurface *, const MMPixelRect *, const struct MMRegion *,
                         const MMFontPackedPaint *);

typedef struct MMFontIndexedPaint
{
    void *context;
    /* Use the host's solid brush for its background fill or inversion. */
    void (*fill)(void *, const MMPixelRect *);
    /* Flush native drawing, activate the palette and read colour references. */
    void (*prepare)(void *, MMPixelMono *, unsigned char *paper_reference);
    void (*background)(void *, MMU32 tagged_bgr);
} MMFontIndexedPaint;

/* Paint indexed glyphs at the legacy half-coverage threshold. Paper is
 * painted before ink. A fill or inversion uses the host's rectangle brush.
 * The target palette stays live through the call and may be refreshed by
 * the host. Callbacks must not throw. */
int mm_font_draw_indexed(const MMPixelImage *, const MMFontPlacement *, const MMFontPaintMask *,
                          MMU32 ink, int mode, MMU32 paper, const MMPixelRect *, const struct MMRegion *,
                          const MMFontIndexedPaint *);

typedef int (*MMFontRunPainter)(void *, const MMFontPlacement *, MMU32 ink, int mode, MMU32 paper);

typedef struct MMFontDrawRun
{
    void *context;
    int (*supports_rgb555)(void *);
    int (*resolve_rgb)(void *, int paper, MMU32 *);
    int (*layout)(void *, int mask, int opaque, MMFontPlacement *);
    MMFontRunPainter indexed, packed;
    void (*outline)(void *, const MMPixelRect *); /* Optional boxed outline. */
} MMFontDrawRun;

/* Depth zero means no pixel surface. Ink and paper use the MM_PIXEL modes.
 * Unsupported operations and failed providers return zero for host fallback.
 * Only indexed draws request a mask during layout. The outline receives the
 * logical rectangle after a successful draw. Callbacks must not throw. */
int mm_font_draw_run(MMI32 depth, int ink, int paper, const MMFontDrawRun *);

typedef struct MMFontNativeDraw
{
    void *context;
    int (*clip)(void *);
    int (*select_font)(void *);
    /* Also selects the font when the bounds require native measurement. */
    int (*bounds)(void *, MMPixelRect *);
    int (*invert_and_sync)(void *, const MMPixelRect *);
    int (*output_and_flush)(void *, MMI32 x, MMI32 y, int opaque, int black_ink);
    void (*outline)(void *, const MMPixelRect *); /* Optional boxed outline. */
} MMFontNativeDraw;

/* Windows fallback for unsupported software text. Ink and paper use the
 * MM_PIXEL modes. Failed callbacks stop the sequence. Callbacks must not
 * throw. The native output uses the anchor except for vertical centering. */
int mm_font_draw_native(MMI32 x, MMI32 y, int vertical, int ink, int paper, const MMFontNativeDraw *);

#ifdef __cplusplus
}
#endif
#endif
