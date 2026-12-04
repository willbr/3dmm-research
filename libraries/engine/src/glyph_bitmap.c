/* Licensed under the MIT License. */
#include "mm/glyph_bitmap.h"
#include <stddef.h>
#include <stdlib.h>

void mm_glyph_mask_clear(MMGlyphMask *mask)
{
    free(mask->coverage);
    mask->coverage = NULL;
    mask->width = 0;
    mask->height = 0;
}

static int source_pitch(const MMGlyphBitmap *bitmap, size_t *pitch)
{
    const size_t stride = bitmap->pitch < 0 ? (MMU32)0 - (MMU32)bitmap->pitch : (MMU32)bitmap->pitch;
    const size_t row_bytes = bitmap->mode == MM_GLYPH_BITMAP_MONO ? (bitmap->width + 7) / 8 : bitmap->width;
    if (!bitmap->pixels || stride < row_bytes || bitmap->rows - 1 > ((size_t)-1 - row_bytes) / stride)
        return 0;
    *pitch = stride;
    return 1;
}

static void prepare_rows(const MMGlyphBitmap *bitmap, size_t pitch, MMI32 scale, MMI32 scaled_width,
                         int italic, MMI32 overstrike, MMGlyphMask *mask)
{
    const unsigned char *row;
    unsigned char *destination, value;
    MMI32 y, x, offset;
    size_t source_y, source_x;

    for (y = 0; y < mask->height; ++y)
    {
        source_y = (size_t)(y / scale);
        if (bitmap->pitch < 0)
            source_y = bitmap->rows - 1 - source_y;
        row = bitmap->pixels + source_y * pitch;
        destination = mask->coverage + (size_t)y * mask->width;
        /* The legacy bitmap oblique shifts each group of four rows. */
        if (italic)
            destination += (mask->height - 1 - y) / 4;
        for (x = 0; x < scaled_width; ++x)
        {
            source_x = (size_t)(x / scale);
            if (bitmap->mode == MM_GLYPH_BITMAP_MONO)
                value = row[source_x / 8] & (0x80 >> (source_x & 7)) ? 255 : 0;
            else
                value = (unsigned char)(bitmap->grays > 1 ? row[source_x] * 255U / (bitmap->grays - 1) : 0);
            /* Legacy bold takes the maximum of the original and each
             * horizontally shifted sample. */
            for (offset = 0; offset <= overstrike; ++offset)
                if (destination[x + offset] < value)
                    destination[x + offset] = value;
        }
    }
}

int mm_glyph_bitmap_prepare(const MMGlyphBitmap *bitmap, MMI32 scale, int italic, MMI32 overstrike, MMGlyphMask *out)
{
    const MMU32 max = 2147483647UL;
    MMGlyphMask mask = {0};
    MMI32 scaled_width, skew;
    size_t pitch = 0, bytes;
    if ((bitmap->mode != MM_GLYPH_BITMAP_MONO && bitmap->mode != MM_GLYPH_BITMAP_GRAY) ||
        scale <= 0 || overstrike < 0 || bitmap->width > max / (MMU32)scale || bitmap->rows > max / (MMU32)scale)
        return 0;
    scaled_width = (MMI32)(bitmap->width * (MMU32)scale);
    mask.height = (MMI32)(bitmap->rows * (MMU32)scale);
    skew = italic && mask.height ? (mask.height - 1) / 4 : 0;
    if ((MMU32)scaled_width > max - (MMU32)skew)
        return 0;
    mask.width = scaled_width + skew;
    if (mask.width && mask.height)
    {
        if ((MMU32)overstrike > max - (MMU32)mask.width)
            return 0;
        mask.width += overstrike;
        if ((size_t)mask.width > (size_t)-1 / (size_t)mask.height ||
            (scaled_width && !source_pitch(bitmap, &pitch)))
            return 0;
        bytes = (size_t)mask.width * (size_t)mask.height;
        mask.coverage = calloc(bytes, 1);
        if (!mask.coverage)
            return 0;
        if (scaled_width)
            prepare_rows(bitmap, pitch, scale, scaled_width, italic, overstrike, &mask);
    }
    mm_glyph_mask_clear(out);
    *out = mask;
    return 1;
}
