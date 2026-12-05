/* Licensed under the MIT License. */
#include "mm/font_metrics.h"
#include "mm/wide.h"

static int round_extent(long value, int negate, MMI32 *out)
{
    const int negative = (value < 0) != negate;
    unsigned long magnitude = value < 0 ? 0UL - (unsigned long)value : (unsigned long)value;
    /* Truncate toward zero after adding 63, even on C89 compilers whose signed
     * division rounds down. Unsigned magnitudes also accommodate LONG_MIN. */
    if (negative)
        magnitude = magnitude > 63UL ? (magnitude - 63UL) / 64UL : 0;
    else
        magnitude = (magnitude + 63UL) / 64UL;
    if (magnitude > (negative ? 0x80000000UL : 0x7fffffffUL))
        return 0;
    *out = mm_signed_word(negative ? 0U - (MMU32)magnitude : (MMU32)magnitude);
    return 1;
}

static int store_word(MMWide wide, MMI32 *out)
{
    const MMI32 word = mm_signed_word(wide.low);
    if (wide.high != (word < 0 ? -1 : 0))
        return 0;
    *out = word;
    return 1;
}

static int scale_extent(MMI32 *value, MMI32 scale)
{
    const MMU32 magnitude = *value < 0 ? 0U - (MMU32)*value : (MMU32)*value;
    const MMU32 limit = *value < 0 ? 0x80000000UL : 0x7fffffffUL;
    if (magnitude > limit / (MMU32)scale)
        return 0;
    *value *= scale;
    return 1;
}

static int scale_cell(MMFontCellMetrics *cell, MMI32 scale)
{
    return scale_extent(&cell->ascent, scale) && scale_extent(&cell->cell_height, scale) &&
           scale_extent(&cell->leading, scale);
}

static int native_cell(const MMFontMetricInput *input, MMFontCellMetrics *cell)
{
    MMI32 descent, height;
    MMWide cell_height, leading;
    if (!round_extent(input->ascender, 0, &cell->ascent) || !round_extent(input->descender, 1, &descent) ||
        !round_extent(input->height, 0, &height))
        return 0;
    cell_height = mm_wide_add(mm_wide_i32(cell->ascent), mm_wide_i32(descent));
    leading = mm_wide_subtract(mm_wide_i32(height), cell_height);
    cell->leading = 0;
    return store_word(cell_height, &cell->cell_height) && (leading.high < 0 || store_word(leading, &cell->leading)) &&
           scale_cell(cell, input->bitmap_scale);
}

static unsigned be16(const unsigned char *bytes)
{
    return ((unsigned)bytes[0] << 8) | bytes[1];
}

static int device_extents(const MMFontOutlineMetrics *outline, MMI32 *ascent, MMI32 *descent)
{
    const unsigned char *bytes = outline->vdmx;
    const size_t size = outline->vdmx_size;
    size_t ratios, i, j, group, count;
    const unsigned char *ratio, *record;
    MMI32 upper, lower;
    if (!bytes || size < 6 || be16(bytes) > 1)
        return 0;
    ratios = be16(bytes + 4);
    if (ratios > (size - 6) / 6)
        return 0;
    for (i = 0; i < ratios; ++i)
    {
        ratio = bytes + 6 + i * 4;
        /* The legacy layout selects the 1:1 ratio or the default group. */
        if ((ratio[1] || ratio[2] || ratio[3]) && (ratio[1] < ratio[2] || ratio[1] > ratio[3]))
            continue;
        group = be16(bytes + 6 + ratios * 4 + i * 2);
        if (group > size || size - group < 4)
            return 0;
        count = be16(bytes + group);
        if (count > (size - group - 4) / 6)
            return 0;
        for (j = 0; j < count; ++j)
        {
            record = bytes + group + 4 + j * 6;
            if (be16(record) != outline->pixels)
                continue;
            upper = be16(record + 2);
            lower = be16(record + 4);
            if (upper >= 0x8000 || (lower && lower < 0x8000) || (!upper && !lower))
                return 0;
            *ascent = upper;
            *descent = lower ? 65536L - lower : 0;
            return 1;
        }
    }
    return 0;
}

static MMU32 outline_pixels(MMU32 units, const MMFontOutlineMetrics *outline)
{
    return (units * outline->pixels + outline->units_per_em / 2) / outline->units_per_em;
}

static int outline_cell(const MMFontOutlineMetrics *outline, MMFontCellMetrics *cell)
{
    MMI32 descent;
    const MMI32 leading_units = (MMI32)outline->ascender - outline->descender + outline->line_gap -
                               outline->win_ascent - outline->win_descent;
    MMU32 leading;
    if (!outline->pixels || outline->pixels > 32767 || !outline->units_per_em)
        return 0;
    /* With 16-bit source metrics and at most 32767 pixels, the unsigned
     * products and added half unit fit in 32 bits. */
    cell->ascent = (MMI32)outline_pixels(outline->win_ascent, outline);
    descent = (MMI32)outline_pixels(outline->win_descent, outline);
    device_extents(outline, &cell->ascent, &descent);
    leading = leading_units > 0 ? outline_pixels((MMU32)leading_units, outline) : 0;
    if (cell->ascent > 2147483647L - descent || leading > 0x7fffffffUL)
        return 0;
    cell->cell_height = cell->ascent + descent;
    cell->leading = (MMI32)leading;
    return 1;
}

static int valid_cell(const MMFontCellMetrics *cell)
{
    return cell->ascent >= 0 && cell->cell_height >= cell->ascent && cell->leading >= 0 &&
           cell->cell_height <= 2147483647L - cell->leading;
}

int mm_font_cell_metrics(const MMFontMetricInput *input, MMFontCellMetrics *out)
{
    MMFontCellMetrics cell;
    if (input->bitmap_scale < 1 || !native_cell(input, &cell))
        return 0;
    if (input->override_cell)
        cell = *input->override_cell;
    else if (input->outline)
    {
        if (!outline_cell(input->outline, &cell))
            return 0;
    }
    else if (input->winfnt)
    {
        cell = *input->winfnt;
        if (!scale_cell(&cell, input->bitmap_scale))
            return 0;
    }
    if (!valid_cell(&cell))
        return 0;
    *out = cell;
    return 1;
}

/* Both offset and extent are nonnegative, making each bound check safe in
 * one word. The intermediate start is itself a published edge. */
static int place_span(MMI32 anchor, MMI32 offset, MMI32 extent, MMI32 *first, MMI32 *last)
{
    MMI32 start;
    if (anchor < (-2147483647L - 1L) + offset)
        return 0;
    start = anchor - offset;
    if (start > 2147483647L - extent)
        return 0;
    *first = start;
    *last = start + extent;
    return 1;
}

static MMI32 half_toward_zero(MMI32 word)
{
    return word < 0 ? -(MMI32)((0U - (MMU32)word) / 2U) : word / 2;
}

static unsigned font_offsets(MMI32 advance, MMI32 height, MMI32 ascent, int horizontal, int vertical,
                             MMI32 *left, MMI32 *top)
{
    unsigned invalid = 0;
    *left = *top = 0;
    switch (horizontal)
    {
    case MM_FONT_ALIGN_LEFT:
        break;
    case MM_FONT_ALIGN_CENTER:
        *left = half_toward_zero(advance);
        break;
    case MM_FONT_ALIGN_RIGHT:
        *left = advance;
        break;
    default:
        invalid |= MM_FONT_INVALID_HORIZONTAL;
        break;
    }
    switch (vertical)
    {
    case MM_FONT_ALIGN_TOP:
        break;
    case MM_FONT_ALIGN_MIDDLE:
        *top = half_toward_zero(height);
        break;
    case MM_FONT_ALIGN_BASELINE:
        *top = ascent;
        break;
    case MM_FONT_ALIGN_BOTTOM:
        *top = height;
        break;
    default:
        invalid |= MM_FONT_INVALID_VERTICAL;
        break;
    }
    return invalid;
}

unsigned mm_font_native_bounds(const MMFontCellMetrics *cell, MMI32 advance, MMI32 x, MMI32 y,
                               int horizontal, int vertical, MMPixelRect *out)
{
    const MMI32 height = mm_signed_word((MMU32)cell->cell_height + (MMU32)cell->leading);
    MMI32 left, top;
    const unsigned invalid = font_offsets(advance, height, cell->ascent, horizontal, vertical, &left, &top);
    out->left = mm_signed_word((MMU32)x - (MMU32)left);
    out->right = mm_signed_word((MMU32)out->left + (MMU32)advance);
    out->top = mm_signed_word((MMU32)y - (MMU32)top);
    out->bottom = mm_signed_word((MMU32)out->top + (MMU32)height);
    return invalid;
}

int mm_font_place(const MMFontCellMetrics *cell, MMI32 advance, MMI32 x, MMI32 y, int horizontal, int vertical,
                  MMFontPlacement *out)
{
    MMFontPlacement placed;
    MMI32 height, left, cell_left, top, cell_top;
    if (advance < 0 || !valid_cell(cell))
        return 0;
    height = cell->cell_height + cell->leading;
    if (font_offsets(advance, height, cell->ascent, horizontal, vertical, &left, &top))
        return 0;
    cell_left = horizontal == MM_FONT_ALIGN_CENTER ? left + advance % 2 : left;
    cell_top = vertical == MM_FONT_ALIGN_BOTTOM ? cell->cell_height : top;
    if (!place_span(x, left, advance, &placed.logical.left, &placed.logical.right) ||
        !place_span(y, top, height, &placed.logical.top, &placed.logical.bottom) ||
        !place_span(x, cell_left, advance, &placed.cell.left, &placed.cell.right) ||
        !place_span(y, cell_top, cell->cell_height, &placed.cell.top, &placed.cell.bottom))
        return 0;
    *out = placed;
    return 1;
}

int mm_font_layout_run(const MMFontRunProvider *provider, MMI32 x, MMI32 y, int horizontal, int vertical, int opaque,
                       MMFontPlacement *out)
{
    MMFontCellMetrics cell;
    MMI32 advance;
    if (!provider->measure(provider->context, &cell, &advance) ||
        !mm_font_place(&cell, advance, x, y, horizontal, vertical, out))
        return 0;
    return !provider->rasterize || provider->rasterize(provider->context, opaque);
}
