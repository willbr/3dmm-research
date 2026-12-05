#ifndef MM_ENGINE_PIXEL_PAINT_H
#define MM_ENGINE_PIXEL_PAINT_H
#include "pixel_raster.h"
#ifdef __cplusplus
extern "C" {
#endif

enum
{
    MM_PIXEL_COLOR,
    MM_PIXEL_CLEAR,
    MM_PIXEL_INVERT
};

typedef struct MMPixelColorInk
{
    MMU32 rgb;
    int mode;
} MMPixelColorInk;

/* Legacy logical colour words carry an RGB value, a palette index, or an
 * exact clear or invert sentinel. These values are also used in movie data. */
#define MM_PIXEL_LOGICAL_INDEX_TAG 0xfeU
#define MM_PIXEL_LOGICAL_CLEAR 0xffffffffUL
#define MM_PIXEL_LOGICAL_INVERT 0xff000000UL

int mm_pixel_logical_colour_mode(MMU32 colour);
int mm_pixel_resolve_logical_ink(MMU32 colour, const unsigned char *palette, MMI32 count, MMPixelColorInk *);

typedef struct MMPixelColorBrush
{
    MMPixelColorInk foreground, background;
    unsigned char pattern[8];
} MMPixelColorBrush;

typedef struct MMPixelLogicalBrush
{
    MMU32 foreground, background;
    const unsigned char *pattern; /* Eight rows or null for solid foreground. */
} MMPixelLogicalBrush;

/* Leave the output intact if either logical colour cannot be resolved. */
int mm_pixel_resolve_logical_brush(const MMPixelLogicalBrush *, const unsigned char *palette, MMI32 colours,
                                   MMPixelColorBrush *);

/* Return zero for a solid fill and put its ink in foreground. A mixed
 * pattern puts clear or invert in foreground when either ink uses it. */
int mm_pixel_normalize_brush(MMPixelColorBrush *);

typedef struct MMPixelInk
{
    MMU32 and_mask, xor_mask;
} MMPixelInk;

/* (old & and_mask) ^ xor_mask. Pattern rows and bits are anchored at (0,0). */
typedef struct MMPixelBrush
{
    MMPixelInk foreground, background;
    unsigned char pattern[8];
} MMPixelBrush;

typedef struct MMPixelMono
{
    MMU32 background_rgb;
    unsigned char background_reference, foreground_reference, alternate_reference;
    int collapse_equal_colours;
} MMPixelMono;

typedef struct MMPixelMonoBrushCache
{
    MMU32 colour, background;
    int valid;
} MMPixelMonoBrushCache;

/* Decode a tagged BGR background for monochrome drawing. A supplied cache
 * takes the current background when selecting a new solid logical colour.
 * A null pattern means solid foreground. A null cache reads live state. */
MMPixelMono mm_pixel_mono_brush(MMPixelMonoBrushCache *, MMU32 background, MMU32 foreground, MMU32 alternate,
                                const unsigned char *pattern);

typedef struct MMPixelCoverage
{
    const unsigned char *pixels;
    MMI32 width, height, pitch;
} MMPixelCoverage;

typedef struct MMPixelPoint
{
    MMI32 x, y;
} MMPixelPoint;

typedef enum MMPixelShapeKind
{
    MM_PIXEL_SHAPE_RECT,
    MM_PIXEL_SHAPE_OVAL,
    MM_PIXEL_SHAPE_POLYGON
} MMPixelShapeKind;

typedef struct MMPixelShape
{
    MMPixelShapeKind kind;
    MMPixelRect bounds;
    const void *points;
    size_t count;
    void (*read_point)(const void *, size_t index, MMPixelPoint *);
} MMPixelShape;

typedef struct MMPixelShapePaint
{
    MMPixelLogicalBrush brush;
    const unsigned char *palette; /* Application colours for logical indices. */
    MMI32 colours, pen_x, pen_y;
    int frame, highlight;
} MMPixelShapePaint;

typedef struct MMPixelShapeServices
{
    void *context;
    void (*flush)(void *);
    int (*monochrome)(void *, MMPixelMono *);
} MMPixelShapeServices;

/* Draw a Studio CPU shape after admitting its logical colours and geometry.
 * The host supplies the synchronization boundary and can read the live
 * monochrome state after that boundary. A failed monochrome callback
 * stops the draw. Callbacks must not throw. A zero result allows fallback. */
int mm_pixel_draw_shape(const MMPixelImage *, const MMPixelShape *, const MMPixelShapePaint *,
                        const MMPixelRect *clip, const struct MMRegion *, const MMPixelShapeServices *);

void mm_pixel_resolve_rgb(const MMPixelColorBrush *, MMPixelBrush *);
int mm_pixel_resolve_indexed(const MMPixelColorBrush *, const unsigned char *palette, MMI32 count, int highlight,
                             MMPixelBrush *);
unsigned char mm_pixel_monochrome_colour(MMU32 rgb, unsigned char reference, const MMPixelMono *,
                                        const unsigned char *palette);
/* Resolves the packed 1-, 4-, 16- and 24-bit formats. Mixed monochrome patterns
 * fail before publishing a brush. An omitted monochrome state uses black and white. */
int mm_pixel_resolve_packed(const MMPixelImage *, const MMPixelColorBrush *, const MMPixelMono *, MMPixelBrush *);

/* Brush painting treats 32-bit samples as native-order XRGB. For a single
 * span, the caller supplies a validated surface and in-range coordinates. */
void mm_pixel_paint_span(const MMPixelSurface *, const MMPixelBrush *, MMI32 y, MMI32 left, MMI32 right);
void mm_pixel_fill_rect(const MMPixelSurface *, const MMPixelBrush *, const MMPixelRect *, const MMPixelRect *clip,
                        const struct MMRegion *, MMI32 frame_x, MMI32 frame_y);
int mm_pixel_fill_oval(const MMPixelSurface *, const MMPixelBrush *, const MMPixelRect *, const MMPixelRect *clip,
                       const struct MMRegion *, MMI32 frame_x, MMI32 frame_y);
int mm_pixel_invert_packed_rect(const MMPixelImage *, const MMPixelRect *, const MMPixelRect *clip,
                                const struct MMRegion *);
int mm_pixel_fill_polygon(const MMPixelSurface *, const MMPixelBrush *, const MMPixelPoint *, size_t count,
                          const MMPixelRect *clip, const struct MMRegion *);
/* Native XRGB blends an 8-bit mask with rounding. Raw coverage replaces a
 * packed sample when its mask is at least 128. */
int mm_pixel_draw_coverage(const MMPixelSurface *, const MMPixelCoverage *, MMI32 x, MMI32 y, MMU32 sample,
                            int blend_rgb, const MMPixelRect *clip, const struct MMRegion *);

#ifdef __cplusplus
}
#endif
#endif
