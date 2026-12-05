/* Kidspace tile layout converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_tile.h"
#include "mm/wide.h"
#include <string.h>

void mm_kidspace_tile_init(MMKidspaceTileLayout *layout, const MMKidspaceTile *tile)
{
    memcpy(layout->horizontal.parts, tile->columns, sizeof(tile->columns));
    memcpy(layout->vertical.parts, tile->rows, sizeof(tile->rows));
    layout->horizontal.extent = tile->width;
    layout->vertical.extent = tile->height;
    layout->horizontal.left_flex = layout->horizontal.right_flex = 0;
    layout->vertical.left_flex = layout->vertical.right_flex = 0;
}

static MMI32 round_flex(MMI32 amount, short thickness, short increment)
{
    MMI32 tail, rounded;
    if (amount <= 0)
        return 0;
    tail = amount % thickness;
    rounded = ((tail + increment - 1) / increment) * increment;
    if (rounded > thickness)
        rounded = thickness;
    return mm_signed_word((MMU32)(amount - tail) + (MMU32)rounded);
}

static void resize_axis(MMKidspaceTileAxis *axis, MMI32 preferred)
{
    const short *parts = axis->parts;
    MMI32 rigid = (MMI32)parts[MM_KIDSPACE_TILE_LEFT] + parts[MM_KIDSPACE_TILE_MIDDLE] + parts[MM_KIDSPACE_TILE_RIGHT];
    short left = parts[MM_KIDSPACE_TILE_LEFT_FLEX], right = parts[MM_KIDSPACE_TILE_RIGHT_FLEX];
    MMI32 available = mm_signed_word((MMU32)preferred + (MMU32)parts[MM_KIDSPACE_TILE_LEFT_BORDER] +
                                      (MMU32)parts[MM_KIDSPACE_TILE_RIGHT_BORDER] - (MMU32)rigid);
    MMI32 share;
    if (available < 0)
        available = 0;
    share = (MMI32)mm_pixel_muldiv((MMU32)available, (MMU32)left, (MMU32)left + (MMU32)right);
    axis->left_flex = round_flex(share, left, parts[MM_KIDSPACE_TILE_LEFT_INCREMENT]);
    available = mm_signed_word((MMU32)available - (MMU32)axis->left_flex);
    axis->right_flex = round_flex(available, right, parts[MM_KIDSPACE_TILE_RIGHT_INCREMENT]);
    axis->extent = mm_signed_word((MMU32)rigid + (MMU32)axis->left_flex + (MMU32)axis->right_flex);
}

void mm_kidspace_tile_resize(MMKidspaceTileLayout *layout, MMI32 width, MMI32 height)
{
    resize_axis(&layout->horizontal, width);
    resize_axis(&layout->vertical, height);
}

void mm_kidspace_tile_content_bounds(const MMKidspaceTileLayout *layout, MMPixelRect *out)
{
    out->left = layout->horizontal.parts[MM_KIDSPACE_TILE_LEFT_BORDER];
    out->top = layout->vertical.parts[MM_KIDSPACE_TILE_LEFT_BORDER];
    out->right = mm_signed_word((MMU32)layout->horizontal.extent -
                                (MMU32)layout->horizontal.parts[MM_KIDSPACE_TILE_RIGHT_BORDER]);
    out->bottom = mm_signed_word((MMU32)layout->vertical.extent -
                                 (MMU32)layout->vertical.parts[MM_KIDSPACE_TILE_RIGHT_BORDER]);
}

static MMI32 registration(const MMKidspaceTileAxis *axis, MMI32 bitmap_origin)
{
    const short *parts = axis->parts;
    MMI32 position = parts[MM_KIDSPACE_TILE_LEFT];
    short left = parts[MM_KIDSPACE_TILE_LEFT_FLEX], right = parts[MM_KIDSPACE_TILE_RIGHT_FLEX];
    MMI32 point = mm_signed_word((MMU32)0 - (MMU32)bitmap_origin);
    if (point < position)
        return point;
    if (point < position + left)
        return position + (MMI32)mm_pixel_muldiv((MMU32)(point - position), (MMU32)axis->left_flex, (MMU32)left);
    point = mm_signed_word((MMU32)point + (MMU32)axis->left_flex - (MMU32)left);
    position += axis->left_flex + parts[MM_KIDSPACE_TILE_MIDDLE];
    if (point < position)
        return point;
    if (point < position + right)
        return position + (MMI32)mm_pixel_muldiv((MMU32)(point - position), (MMU32)axis->right_flex, (MMU32)right);
    return mm_signed_word((MMU32)point + (MMU32)axis->right_flex - (MMU32)right);
}

void mm_kidspace_tile_bounds(const MMKidspaceTileLayout *layout, const MMPixelRect *bitmap, MMPixelRect *out)
{
    MMU32 x = bitmap ? (MMU32)registration(&layout->horizontal, bitmap->left) : 0;
    MMU32 y = bitmap ? (MMU32)registration(&layout->vertical, bitmap->top) : 0;
    out->left = mm_signed_word((MMU32)0 - x);
    out->top = mm_signed_word((MMU32)0 - y);
    out->right = mm_signed_word((MMU32)layout->horizontal.extent - x);
    out->bottom = mm_signed_word((MMU32)layout->vertical.extent - y);
}

static MMI32 sample_axis(const MMKidspaceTileAxis *axis, MMI32 point)
{
    const short *parts = axis->parts;
    MMI32 position = parts[MM_KIDSPACE_TILE_LEFT];
    short left = parts[MM_KIDSPACE_TILE_LEFT_FLEX], right = parts[MM_KIDSPACE_TILE_RIGHT_FLEX];
    if (point < position)
        return point;
    if (point < position + axis->left_flex)
        return position + (point - position) % left;
    point += left - axis->left_flex;
    position += (MMI32)left + parts[MM_KIDSPACE_TILE_MIDDLE];
    if (point < position)
        return point;
    if (point < position + axis->right_flex)
        return position + (point - position) % right;
    return point + right - axis->right_flex;
}

int mm_kidspace_tile_sample(const MMKidspaceTileLayout *layout, MMI32 x, MMI32 y, MMI32 *source_x, MMI32 *source_y)
{
    if (x < 0 || x >= layout->horizontal.extent || y < 0 || y >= layout->vertical.extent)
        return 0;
    *source_x = sample_axis(&layout->horizontal, x);
    *source_y = sample_axis(&layout->vertical, y);
    return 1;
}
