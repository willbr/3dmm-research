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
    if (cell.ascent < 0 || cell.cell_height < cell.ascent || cell.leading < 0 ||
        cell.cell_height > 2147483647L - cell.leading)
        return 0;
    *out = cell;
    return 1;
}
