/* Licensed under the MIT License. */
#include "mm/glyph_bitmap.h"
#include "mm/wide.h"

static long round_advance(long advance)
{
    /* Preserve truncation toward zero after adding half a pixel. Unsigned
     * addition also accommodates LONG_MAX, and division never sees a negative. */
    if (advance < -32)
        return -(-(advance + 32) / 64);
    if (advance < 0)
        return 0;
    return (long)(((unsigned long)advance + 32UL) / 64UL);
}

static int scaled_offset(MMI32 origin, long offset, MMI32 scale, int subtract, MMI32 *out)
{
    const unsigned long magnitude = offset < 0 ? 0UL - (unsigned long)offset : (unsigned long)offset;
    const int negative = (offset < 0) != subtract;
    const MMU32 base = (MMU32)origin;
    const MMU32 room = negative ? 0x80000000UL + base : 0x7fffffffUL - base;
    MMU32 scaled;
    /* Limit the product using the destination range so a large bearing can
     * still cancel part of the origin and land inside the signed range. */
    if (magnitude > room / (MMU32)scale)
        return 0;
    scaled = (MMU32)magnitude * (MMU32)scale;
    *out = mm_signed_word(negative ? base - scaled : base + scaled);
    return 1;
}

int mm_glyph_layout_step(MMGlyphLayout *layout, long advance, MMI32 left, MMI32 top, MMGlyphPosition *position)
{
    MMI32 pen;
    MMGlyphPosition glyph;
    if (layout->pen < 0 || layout->ascent < 0 || layout->scale < 1)
        return 0;
    if (!scaled_offset(layout->pen, round_advance(advance) + (layout->legacy_bold != 0), layout->scale, 0, &pen) ||
        pen < 0)
        return 0;
    if (position)
    {
        if (!scaled_offset(layout->pen, left, layout->scale, 0, &glyph.x) ||
            !scaled_offset(layout->ascent, top, layout->scale, 1, &glyph.y))
            return 0;
        *position = glyph;
    }
    layout->pen = pen;
    return 1;
}
