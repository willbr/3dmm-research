/* Licensed under the MIT License. */
#include "mm/font_sfnt.h"
#include "mm/freetype_host.h"
#include <stdlib.h>
#include <windows.h>

typedef struct GdiSfntReader
{
    HDC dc;
    unsigned char *bytes;
    size_t size, capacity;
} GdiSfntReader;

static MMU32 read_table(void *context, const unsigned char *tag, unsigned char *bytes, MMU32 count)
{
    const GdiSfntReader *reader = context;
    const DWORD table = tag ? (DWORD)tag[0] | ((DWORD)tag[1] << 8) |
                                  ((DWORD)tag[2] << 16) | ((DWORD)tag[3] << 24) : 0;
    return GetFontData(reader->dc, table, 0, bytes, count);
}

static unsigned char *resize_sfnt(void *context, size_t size)
{
    GdiSfntReader *reader = context;
    unsigned char *grown;
    size_t capacity;
    if (size > reader->capacity)
    {
        capacity = reader->capacity <= 2147483647UL / 2 ? reader->capacity * 2 : size;
        if (capacity < size)
            capacity = size;
        grown = realloc(reader->bytes, capacity);
        if (!grown)
            return NULL;
        reader->bytes = grown;
        reader->capacity = capacity;
    }
    reader->size = size;
    return reader->bytes;
}

MMFreeTypeFace *mm_freetype_open_gdi_font(void *native_font, int *underline)
{
    GdiSfntReader reader = {0};
    MMFontSfntHost host = {NULL, read_table, resize_sfnt};
    MMFreeTypeData sfnt;
    MMFreeTypeData *font_data = NULL;
    MMFreeTypeGdiRequest request;
    LOGFONTW description;
    TEXTMETRICW metrics;
    HGDIOBJ previous;
    MMFreeTypeFace *face = NULL;

    if (!native_font || GetObjectW((HFONT)native_font, sizeof(description), &description) != (int)sizeof(description))
        return NULL;
    reader.dc = CreateCompatibleDC(NULL);
    if (!reader.dc)
        return NULL;
    previous = SelectObject(reader.dc, (HFONT)native_font);
    if (previous && previous != HGDI_ERROR && GetTextMetricsW(reader.dc, &metrics))
    {
        host.context = &reader;
        if (mm_font_sfnt_rebuild(&host))
        {
            sfnt.bytes = reader.bytes;
            sfnt.size = reader.size;
            sfnt.owner = reader.bytes;
            sfnt.release = free;
            font_data = &sfnt;
        }
        else
            free(reader.bytes);

        request.family = description.lfFaceName;
        request.height = description.lfHeight;
        request.cell.ascent = metrics.tmAscent;
        request.cell.cell_height = metrics.tmHeight;
        request.cell.leading = metrics.tmExternalLeading;
        request.bold = description.lfWeight >= FW_BOLD;
        request.italic = description.lfItalic != 0;
        face = mm_freetype_open_gdi_selected(&request, font_data);
        if (face && underline)
            *underline = description.lfUnderline != 0;
    }
    DeleteDC(reader.dc);
    return face;
}
