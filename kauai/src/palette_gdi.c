/* Palette handling moved from Kauai gfxwin.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "palette_gdi.h"
#include "mm/indexed_display.h"
#include "mm/pixel_paint.h"
#include "mm/wide.h"
#include <string.h>
#include <windows.h>

typedef struct GdiPaletteTable
{
    WORD version, count;
    PALETTEENTRY entries[256];
} GdiPaletteTable;

typedef char PaletteTableLayout[(offsetof(GdiPaletteTable, entries) == offsetof(LOGPALETTE, palPalEntry)) ? 1 : -1];

static size_t limit_count(size_t count, size_t limit)
{
    return count < limit ? count : limit;
}

int mm_gdi_palette_device_indexed(void *dc)
{
    return (GetDeviceCaps((HDC)dc, RASTERCAPS) & RC_PALETTE) != 0;
}

int mm_gdi_palette_ensure_identity(MMGdiPalette *palette, const MMStorageAllocator *allocator)
{
    MMCollectionStorage storage;
    GdiPaletteTable *table;
    unsigned index;
    if (palette->identity)
        return 1;
    if (mm_storage_init(&storage, allocator) != MM_STORAGE_OK ||
        mm_storage_resize_exact(&storage, 0, sizeof(*table), MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        return 0;

    table = (GdiPaletteTable *)storage.buffers[0].data;
    table->version = 0x0300;
    table->count = 256;
    for (index = 0; index < 256; ++index)
    {
        table->entries[index].peRed = (BYTE)index;
        table->entries[index].peGreen = table->entries[index].peBlue = 0;
        table->entries[index].peFlags = PC_EXPLICIT;
    }
    palette->identity = CreatePalette((const LOGPALETTE *)table);
    mm_storage_dispose(&storage);
    return palette->identity != NULL;
}

int mm_gdi_palette_realize(void *native_dc, void *palette)
{
    HDC dc = (HDC)native_dc;
    SelectPalette(dc, (HPALETTE)palette, FALSE);
    return mm_signed_word((MMU32)RealizePalette(dc));
}

static void invalidate_windows(HWND window)
{
    HWND current = window, next;
    for (;;)
    {
        InvalidateRect(current, NULL, FALSE);
        next = GetWindow(current, GW_CHILD);
        if (next)
        {
            current = next;
            continue;
        }
        while (current != window && !(next = GetWindow(current, GW_HWNDNEXT)))
        {
            current = GetParent(current);
            if (!current)
                return;
        }
        if (current == window)
            return;
        current = next;
    }
}

MMI32 mm_gdi_palette_window(void *native_window, void *palette, int invalidate)
{
    HWND window = (HWND)native_window;
    HDC dc;
    MMI32 result;
    if (!palette)
        return 0;
    dc = GetDC(window);
    if (!dc)
        return -1;
    result = mm_gdi_palette_realize(dc, palette);
    if (result > 0 && invalidate)
        invalidate_windows(window);
    ReleaseDC(window, dc);
    return result;
}

static HPALETTE create_full_palette(HDC dc)
{
    GdiPaletteTable table = {0};
    HPALETTE palette;
    unsigned i;
    /* Claim a full palette before reducing its size so the first small
     * update does not share another logical palette's index space. */
    table.version = 0x0300;
    table.count = 256;
    for (i = 0; i < 256; ++i)
        table.entries[i].peFlags = PC_NOCOLLAPSE;
    palette = CreatePalette((const LOGPALETTE *)&table);
    if (palette)
    {
        SelectPalette(dc, palette, TRUE);
        RealizePalette(dc);
    }
    return palette;
}

static void set_entry(PALETTEENTRY *entry, const unsigned char *bgr, BYTE flags)
{
    entry->peRed = bgr[2];
    entry->peGreen = bgr[1];
    entry->peBlue = bgr[0];
    entry->peFlags = flags;
}

static const unsigned char *static_colours(HDC dc, PALETTEENTRY system[20], unsigned char reserved[80])
{
    unsigned i;
    if (GetSystemPaletteEntries(dc, 0, 10, system) != 10 ||
        GetSystemPaletteEntries(dc, 246, 10, system + 10) != 10)
        return NULL;
    for (i = 0; i < 20; ++i)
    {
        reserved[4 * i] = system[i].peBlue;
        reserved[4 * i + 1] = system[i].peGreen;
        reserved[4 * i + 2] = system[i].peRed;
        reserved[4 * i + 3] = 0;
    }
    return reserved;
}

static MMGdiPaletteResult set_indexed_palette(MMGdiPalette *state, HDC dc, unsigned char colours[1024],
                                               size_t *count, const unsigned char *requested,
                                               size_t requested_count, MMU32 flags)
{
    PALETTEENTRY entries[256] = {{0}}, system[20];
    unsigned char reserved[80];
    const unsigned char *identity = NULL;
    HPALETTE palette = (HPALETTE)state->logical;
    size_t i, updated = *count;
    BYTE entry_flags;
    int animate, resized = 1;

    if (!palette)
    {
        palette = create_full_palette(dc);
        if (!palette)
            return MM_GDI_PALETTE_FAILED;
        state->logical = palette;
        *count = updated = 256;
        flags &= ~(MMU32)MM_DISPLAY_PALETTE_ANIMATE;
    }
    if (flags & MM_DISPLAY_PALETTE_INIT_ANIMATION)
        flags &= ~(MMU32)MM_DISPLAY_PALETTE_ANIMATE;
    animate = (flags & MM_DISPLAY_PALETTE_ANIMATE) != 0;
    if (!requested_count)
    {
        if (animate)
            return MM_GDI_PALETTE_UNCHANGED;
        if (*count)
        {
            GetSystemPaletteEntries(dc, 0, 1, entries);
            SetPaletteEntries(palette, 0, 1, entries);
            resized = ResizePalette(palette, 1);
            *count = 0;
        }
        mm_gdi_palette_realize(dc, palette);
        return resized ? MM_GDI_PALETTE_CHANGED : MM_GDI_PALETTE_SHRINK_FAILED;
    }

    if (!animate && requested_count > *count && !ResizePalette(palette, (UINT)requested_count))
        return MM_GDI_PALETTE_FAILED;
    if (flags & MM_DISPLAY_PALETTE_IDENTITY)
        identity = static_colours(dc, system, reserved);
    mm_display_palette_set_reserved(colours, &updated, requested, requested_count, flags, identity);

    if (!animate)
    {
        /* Seed entries outside the update range with the current GDI
         * values. Unavailable entries start at zero. */
        GetPaletteEntries(palette, 0, (UINT)updated, entries);
        if (flags & MM_DISPLAY_PALETTE_IDENTITY)
        {
            for (i = 0; i < 20; ++i)
            {
                size_t index = i < 10 ? i : i + 236;
                if (identity)
                    entries[index] = system[i];
                else
                    set_entry(&entries[index], colours + 4 * index, 0);
            }
        }
    }
    entry_flags = (flags & (MM_DISPLAY_PALETTE_INIT_ANIMATION | MM_DISPLAY_PALETTE_ANIMATE)) ?
                  PC_RESERVED : PC_NOCOLLAPSE;
    for (i = 10; i < limit_count(updated, 246); ++i)
        set_entry(&entries[i], colours + 4 * i, entry_flags);

    if (animate)
    {
        if (updated > 10)
            AnimatePalette(palette, 10, (UINT)(limit_count(updated, 246) - 10), entries + 10);
    }
    else
    {
        SetPaletteEntries(palette, 0, (UINT)updated, entries);
        if (updated < *count)
            resized = ResizePalette(palette, (UINT)updated);
        *count = updated;
        mm_gdi_palette_realize(dc, palette);
    }
    return resized ? MM_GDI_PALETTE_CHANGED : MM_GDI_PALETTE_SHRINK_FAILED;
}

MMGdiPaletteResult mm_gdi_palette_set(MMGdiPalette *state, void *native_dc, unsigned char colours[1024], size_t *count,
                                      const unsigned char *requested, size_t requested_count, MMU32 flags)
{
    MMGdiPaletteResult result;
    if (!colours || !count || *count > 256 || (!requested && requested_count))
        return MM_GDI_PALETTE_FAILED;

    if (state->device_indexed)
        result = set_indexed_palette(state, (HDC)native_dc, colours, count, requested,
                                     limit_count(requested_count, 256), flags);
    else if (mm_display_palette_set(colours, count, requested, requested_count, flags) == MM_DISPLAY_PALETTE_CHANGED)
        result = MM_GDI_PALETTE_CHANGED;
    else
        result = MM_GDI_PALETTE_UNCHANGED;
    if (result == MM_GDI_PALETTE_CHANGED || result == MM_GDI_PALETTE_SHRINK_FAILED)
        ++state->generation;
    return result;
}

static void set_table(const MMGdiPaletteTarget *target, const unsigned char *colours, size_t count)
{
    count = limit_count(count, (size_t)1 << target->depth);
    if (!count)
        return;
    if (target->native_table)
        SetDIBColorTable((HDC)target->dc, 0, (UINT)count, (const RGBQUAD *)colours);
    if (target->cpu_table)
        memmove(target->cpu_table, colours, count * sizeof(RGBQUAD));
}

void mm_gdi_palette_sync(MMGdiPortPalette *port, const MMGdiPaletteTarget *target, const MMGdiPalette *state,
                          const unsigned char *colours, size_t count)
{
    HDC dc = (HDC)target->dc;
    if (port->generation == state->generation || !colours)
        return;
    if (target->pixel_backed)
    {
        if (!port->private_table && target->depth >= 2 && target->depth <= 8)
            set_table(target, colours, count);
    }
    else if (!port->map_indices && state->logical)
    {
        if (SelectPalette(dc, (HPALETTE)state->logical, FALSE))
            RealizePalette(dc);
        else
            port->map_indices = 1;
    }
    port->generation = state->generation;
}

void mm_gdi_palette_private(MMGdiPortPalette *port, const MMGdiPaletteTarget *target, const MMGdiPalette *state,
                             const unsigned char *colours, size_t count)
{
    if (!colours)
    {
        if (port->private_table)
        {
            port->private_table = 0;
            port->generation = state->generation - 1U;
        }
    }
    else if (target->depth >= 2 && target->depth <= 8)
    {
        set_table(target, colours, count);
        port->private_table = 1;
    }
}

void mm_gdi_palette_read_table(void *dc, MMI32 depth, unsigned char *colours)
{
    if (depth > 0 && depth <= 8)
        GetDIBColorTable((HDC)dc, 0, 1U << depth, (RGBQUAD *)colours);
}

MMU32 mm_gdi_palette_colour(const MMGdiPalette *state, const MMGdiPortPalette *port, const unsigned char *colours,
                            size_t count, MMU32 logical_colour)
{
    const MMU32 index = logical_colour & 255U;
    const unsigned char *colour;
    if ((logical_colour >> 24) != MM_PIXEL_LOGICAL_INDEX_TAG)
        return PALETTERGB(logical_colour >> 16, logical_colour >> 8, logical_colour);
    if ((state->device_indexed && !port->map_indices) || !colours || index >= count)
        return PALETTEINDEX(index);
    colour = colours + 4 * index;
    return RGB(colour[2], colour[1], colour[0]);
}

unsigned char mm_gdi_palette_reference(const MMGdiPalette *state, const MMGdiPortPalette *port,
                                       const unsigned char *colours, size_t count, MMU32 logical_colour)
{
    if (mm_pixel_logical_colour_mode(logical_colour) != MM_PIXEL_COLOR)
        return 0;
    return (unsigned char)(mm_gdi_palette_colour(state, port, colours, count, logical_colour) >> 24);
}
