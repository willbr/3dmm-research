/* Licensed under the MIT License. */
#include "mm/glyph_bitmap.h"
#include <string.h>

/* The origin is included in the run bounds. Only the positive part of a
 * right or bottom edge can enlarge them. Keep that edge unsigned until
 * checking the total span. */
static MMU32 positive_edge(MMI32 origin, MMI32 extent)
{
    if (origin < 0 && (MMU32)extent <= 0U - (MMU32)origin)
        return 0;
    return (MMU32)origin + (MMU32)extent;
}

static int axis_size(MMI32 start, MMU32 end, MMI32 *size)
{
    const MMU32 negative = 0U - (MMU32)start;
    if (negative > 2147483647UL || end > 2147483647UL - negative)
        return 0;
    *size = (MMI32)(end + negative);
    return 1;
}

static int run_bounds(const MMGlyphRun *run, MMGlyphBounds *bounds)
{
    MMPositionedGlyph glyph;
    MMI32 left = 0, top = 0;
    MMU32 right, bottom, edge;
    size_t i;
    if (run->advance < 0 || run->cell_height < 0 || run->ascent < 0 || run->ascent > run->cell_height)
        return 0;
    right = run->opaque ? (MMU32)run->advance : 0;
    bottom = run->opaque ? (MMU32)run->cell_height : 0;
    for (i = 0; i < run->count; ++i)
    {
        run->glyph(run->context, i, &glyph);
        if (glyph.mask->width < 0 || glyph.mask->height < 0 ||
            (glyph.mask->width && glyph.mask->height && !glyph.mask->coverage))
            return 0;
        if (glyph.x < left)
            left = glyph.x;
        if (glyph.y < top)
            top = glyph.y;
        edge = positive_edge(glyph.x, glyph.mask->width);
        if (edge > right)
            right = edge;
        edge = positive_edge(glyph.y, glyph.mask->height);
        if (edge > bottom)
            bottom = edge;
    }
    if (run->underline && run->advance)
    {
        if ((MMU32)run->advance > right)
            right = (MMU32)run->advance;
        edge = (MMU32)run->ascent + 2;
        if (edge > bottom)
            bottom = edge;
    }
    if ((!right && !left) || (!bottom && !top))
        return 1;
    bounds->left = left;
    bounds->top = top;
    return axis_size(left, right, &bounds->width) && axis_size(top, bottom, &bounds->height);
}

static void compose_glyph(unsigned char *coverage, const MMGlyphBounds *bounds, const MMPositionedGlyph *glyph)
{
    const MMGlyphMask *mask = glyph->mask;
    const size_t x = (MMU32)glyph->x - (MMU32)bounds->left;
    const size_t y = (MMU32)glyph->y - (MMU32)bounds->top;
    const unsigned char *source;
    unsigned char *destination;
    MMI32 row, col;
    if (!mask->width || !mask->height)
        return;
    for (row = 0; row < mask->height; ++row)
    {
        destination = coverage + (y + (size_t)row) * (size_t)bounds->width + x;
        source = mask->coverage + (size_t)row * (size_t)mask->width;
        for (col = 0; col < mask->width; ++col)
            if (destination[col] < source[col])
                destination[col] = source[col];
    }
}

int mm_glyph_run_compose(const MMGlyphRun *run, MMGlyphBounds *out,
                         void *context, int (*allocate)(void *, size_t, int, MMGlyphPlanes *))
{
    MMGlyphBounds bounds = {0};
    MMGlyphPlanes planes = {0};
    MMPositionedGlyph glyph;
    size_t stride, bytes, x, y, i;
    MMI32 row;
    if (!run_bounds(run, &bounds))
        return 0;
    if (bounds.width && bounds.height)
    {
        stride = (size_t)bounds.width;
        if (stride > (size_t)-1 / (size_t)bounds.height)
            return 0;
        bytes = stride * (size_t)bounds.height;
        if (!allocate(context, bytes, run->opaque, &planes) || !planes.coverage ||
            (run->opaque && !planes.background))
            return 0;
        x = 0U - (MMU32)bounds.left;
        y = 0U - (MMU32)bounds.top;
        if (run->opaque && run->advance)
            for (row = 0; row < run->cell_height; ++row)
                memset(planes.background + (y + (size_t)row) * stride + x, 255, (size_t)run->advance);
        for (i = 0; i < run->count; ++i)
        {
            run->glyph(run->context, i, &glyph);
            compose_glyph(planes.coverage, &bounds, &glyph);
        }
        if (run->underline && run->advance)
            memset(planes.coverage + (y + (size_t)run->ascent + 1) * stride + x, 255, (size_t)run->advance);
    }
    *out = bounds;
    return 1;
}
