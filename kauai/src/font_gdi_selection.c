/* Licensed under the MIT License. */
#include "font_gdi_selection.h"
#include "font_gdi_raster.h"
#include <limits.h>
#include <string.h>
#include <windows.h>

typedef char LogFontPrefixMatches[(offsetof(LOGFONTA, lfFaceName) == offsetof(LOGFONTW, lfFaceName)) ? 1 : -1];

void *mm_gdi_logical_font_open(const MMGdiLogicalFont *font)
{
    LOGFONTA ansi = {0};
    const size_t prefix = offsetof(LOGFONTA, lfFaceName);

    if (!font->family || font->length >= LF_FACESIZE || (font->unit != 1 && font->unit != 2) ||
        font->pixels == LONG_MIN)
        return NULL;
    if (font->attributes)
        memcpy(&ansi, font->attributes, prefix);
    else
    {
        ansi.lfCharSet = DEFAULT_CHARSET;
        ansi.lfPitchAndFamily = font->fixed_pitch ? FIXED_PITCH : VARIABLE_PITCH;
    }
    ansi.lfHeight = -font->pixels;
    ansi.lfWidth = 0;
    ansi.lfWeight = font->style & MM_GDI_FONT_BOLD ? FW_BOLD : FW_NORMAL;
    ansi.lfItalic = (font->style & MM_GDI_FONT_ITALIC) != 0;
    ansi.lfUnderline = (font->style & MM_GDI_FONT_UNDERLINE) != 0;
    if (font->unit == 1)
    {
        memcpy(ansi.lfFaceName, font->family, font->length);
        return CreateFontIndirectA(&ansi);
    }
    else
    {
        LOGFONTW wide = {0};
        memcpy(&wide, &ansi, prefix);
        memcpy(wide.lfFaceName, font->family, font->length * sizeof(*wide.lfFaceName));
        return CreateFontIndirectW(&wide);
    }
}

static HFONT select_font(HDC dc, HFONT font)
{
    HGDIOBJ previous = font ? SelectObject(dc, font) : NULL;
    return previous == HGDI_ERROR ? NULL : (HFONT)previous;
}

void mm_gdi_font_selection_init(MMGdiFontSelection *selection, void *native_dc)
{
    selection->previous = select_font((HDC)native_dc, (HFONT)GetStockObject(SYSTEM_FONT));
}

int mm_gdi_font_selection_set(MMGdiFontSelection *selection, void *native_dc, const MMGdiFontKey *key,
                              int horizontal, int vertical, void *context, void *(*create)(void *))
{
    HDC dc = (HDC)native_dc;
    if (!dc)
        return 0;
    if (!selection->font || selection->key.family != key->family || selection->key.pixels != key->pixels ||
        selection->key.style != key->style)
    {
        HFONT font = (HFONT)create(context);
        HFONT previous;
        if (!font)
            return 0;
        previous = select_font(dc, font);
        if (!previous)
        {
            DeleteObject(font);
            return 0;
        }
        if (selection->font)
            DeleteObject((HFONT)selection->font);
        else if (!selection->previous)
            selection->previous = previous;
        selection->font = font;
        selection->key = *key;
    }
    if (!selection->aligned || selection->horizontal != horizontal || selection->vertical != vertical)
    {
        mm_gdi_set_text_alignment(dc, horizontal, vertical);
        selection->horizontal = horizontal;
        selection->vertical = vertical;
        selection->aligned = 1;
    }
    return 1;
}

void mm_gdi_font_selection_clear(MMGdiFontSelection *selection, void *borrowed_dc)
{
    static const MMGdiFontSelection empty = {0};
    HDC dc = (HDC)borrowed_dc;
    if (dc && (selection->font || selection->previous))
    {
        HFONT system = (HFONT)GetStockObject(SYSTEM_FONT);
        HFONT active = selection->font ? (HFONT)selection->font : system;
        HFONT restore = selection->previous ? (HFONT)selection->previous : system;
        if (GetCurrentObject(dc, OBJ_FONT) == active && !select_font(dc, restore) && restore != system)
            select_font(dc, system);
    }
    if (selection->font)
        DeleteObject((HFONT)selection->font);
    *selection = empty;
}
