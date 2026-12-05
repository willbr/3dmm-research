/* Kidspace tile layout converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_tile.h"
#include "mm/script_kidspace.h"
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

typedef struct TileSpanVisitor
{
    MMI32 clip_start, clip_end;
    int (*visit)(void *context, MMI32 start, MMI32 end, MMI32 origin);
    void *context;
} TileSpanVisitor;

static int visit_span(const TileSpanVisitor *visitor, MMI32 start, MMI32 end, MMI32 offset)
{
    MMI32 origin = start + offset;
    if (start < visitor->clip_start)
        start = visitor->clip_start;
    if (end > visitor->clip_end)
        end = visitor->clip_end;
    return start >= end || visitor->visit(visitor->context, start, end, origin);
}

/* The first draw combines a fixed section and its first repetition. Keeping
 * that group intact also preserves the overlap from a negative middle part. */
static int visit_group(const TileSpanVisitor *visitor, MMI32 start, MMI32 end, short fixed, short repeat, MMI32 offset)
{
    MMI32 first_end = start + fixed + repeat;
    if (first_end > end)
        first_end = end;
    if (!visit_span(visitor, start, first_end, offset))
        return 0;
    start = first_end;
    if (start >= end || visitor->clip_start >= end)
        return 1;
    /* Any span left after the first one has a positive repeat thickness. */
    if (start < visitor->clip_start)
        start += ((visitor->clip_start - start) / repeat) * repeat;
    offset -= fixed;
    for (; start < end && start < visitor->clip_end; start += repeat)
    {
        MMI32 next = start + repeat;
        if (next > end)
            next = end;
        if (!visit_span(visitor, start, next, offset))
            return 0;
    }
    return 1;
}

static int visit_axis(const MMKidspaceTileAxis *axis, const TileSpanVisitor *visitor)
{
    const short *parts = axis->parts;
    short left = parts[MM_KIDSPACE_TILE_LEFT], middle = parts[MM_KIDSPACE_TILE_MIDDLE];
    short left_repeat = parts[MM_KIDSPACE_TILE_LEFT_FLEX], right_repeat = parts[MM_KIDSPACE_TILE_RIGHT_FLEX];
    MMI32 left_end = (MMI32)left + axis->left_flex;
    MMI32 right_start = left_end + middle + axis->right_flex;
    MMI32 middle_offset = -(MMI32)left - left_repeat;
    return visit_group(visitor, 0, left_end, left, left_repeat, 0) &&
           visit_group(visitor, left_end, right_start, middle, right_repeat, middle_offset) &&
           visit_span(visitor, right_start, axis->extent, middle_offset - middle - right_repeat);
}

typedef struct TileDrawing
{
    TileSpanVisitor horizontal;
    const MMKidspaceTileAxis *axis;
    MMU32 bitmap_width, bitmap_height;
    MMI32 top, bottom, origin_y;
    MMKidspaceTileDraw draw;
    void *context;
} TileDrawing;

static int draw_cell(void *context, MMI32 left, MMI32 right, MMI32 origin_x)
{
    TileDrawing *drawing = (TileDrawing *)context;
    MMPixelRect clip, destination;
    clip.left = left;
    clip.right = right;
    clip.top = drawing->top;
    clip.bottom = drawing->bottom;
    destination.left = origin_x;
    destination.top = drawing->origin_y;
    destination.right = mm_signed_word((MMU32)origin_x + drawing->bitmap_width);
    destination.bottom = mm_signed_word((MMU32)drawing->origin_y + drawing->bitmap_height);
    return drawing->draw(drawing->context, &clip, &destination);
}

static int draw_row(void *context, MMI32 top, MMI32 bottom, MMI32 origin_y)
{
    TileDrawing *drawing = (TileDrawing *)context;
    drawing->top = top;
    drawing->bottom = bottom;
    drawing->origin_y = origin_y;
    return visit_axis(drawing->axis, &drawing->horizontal);
}

void mm_kidspace_tile_draw(const MMKidspaceTileLayout *layout, const MMPixelRect *bitmap, const MMPixelRect *clip,
                          MMKidspaceTileDraw draw, void *context)
{
    TileDrawing drawing;
    TileSpanVisitor vertical;
    /* The legacy row check uses the layout width. Individual cells still
     * use the original clip because a negative middle can overlap cells. */
    if (clip->left >= clip->right || clip->top >= clip->bottom || clip->right <= 0 ||
        clip->left >= layout->horizontal.extent || layout->horizontal.extent <= 0)
        return;
    drawing.horizontal.clip_start = clip->left;
    drawing.horizontal.clip_end = clip->right;
    drawing.horizontal.visit = draw_cell;
    drawing.horizontal.context = &drawing;
    drawing.axis = &layout->horizontal;
    drawing.bitmap_width = (MMU32)bitmap->right - (MMU32)bitmap->left;
    drawing.bitmap_height = (MMU32)bitmap->bottom - (MMU32)bitmap->top;
    drawing.draw = draw;
    drawing.context = context;
    vertical.clip_start = clip->top;
    vertical.clip_end = clip->bottom;
    vertical.visit = draw_row;
    vertical.context = &drawing;
    visit_axis(&layout->vertical, &vertical);
}

void mm_kidspace_tiled_bitmap_init(MMKidspaceTiledBitmap *tile, const MMKidspaceTile *record, MMResourceCache *cache,
                                   MMResourceBlockReader reader)
{
    mm_kidspace_tile_init(&tile->layout, record);
    mm_kidspace_bitmap_init(&tile->bitmap, cache, MM_KIDSPACE_TAG_BITMAP, record->bitmap, reader);
}

int mm_kidspace_tiled_bitmap_hit(const MMKidspaceTiledBitmap *tile, MMI32 x, MMI32 y)
{
    MMI32 source_x, source_y;
    if (!mm_kidspace_tile_sample(&tile->layout, x, y, &source_x, &source_y))
        return 0;
    return mm_kidspace_bitmap_hit(&tile->bitmap, source_x, source_y);
}

int mm_kidspace_tiled_bitmap_bounds(const MMKidspaceTiledBitmap *tile, MMPixelRect *out)
{
    MMPixelRect bitmap;
    int status = mm_kidspace_bitmap_bounds(&tile->bitmap, 0, &bitmap);
    mm_kidspace_tile_bounds(&tile->layout, status == MM_KIDSPACE_BITMAP_MISSING ? NULL : &bitmap, out);
    return status;
}

typedef struct TiledBitmapDrawing
{
    MMMaskedOwner *owner;
    MMKidspaceTiledBitmapDraw draw;
    void *context;
} TiledBitmapDrawing;

static int draw_bitmap_cell(void *context, const MMPixelRect *clip, const MMPixelRect *destination)
{
    TiledBitmapDrawing *drawing = (TiledBitmapDrawing *)context;
    return drawing->draw(drawing->context, drawing->owner, clip, destination);
}

int mm_kidspace_tiled_bitmap_draw(const MMKidspaceTiledBitmap *tile, const MMPixelRect *clip,
                                  MMKidspaceTiledBitmapDraw draw, void *context)
{
    TiledBitmapDrawing drawing;
    MMPixelRect bitmap;
    drawing.owner = mm_kidspace_bitmap_fetch(&tile->bitmap);
    if (!drawing.owner)
        return MM_KIDSPACE_BITMAP_MISSING;
    drawing.draw = draw;
    drawing.context = context;
    mm_masked_bounds(mm_masked_owner_bitmap(drawing.owner), mm_masked_native_big_endian(), &bitmap);
    mm_kidspace_tile_draw(&tile->layout, &bitmap, clip, draw_bitmap_cell, &drawing);
    mm_masked_owner_release(drawing.owner);
    return 1;
}
