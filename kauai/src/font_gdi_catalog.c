/* Licensed under the MIT License. */
#include "font_gdi_catalog.h"
#include "mm/native_text.h"
#include "mm/string_ops.h"
#include <windows.h>

typedef char LogFontPrefixesFit[
    (sizeof(MMGdiFontAttributes) == offsetof(LOGFONTA, lfFaceName) &&
     sizeof(MMGdiFontAttributes) == offsetof(LOGFONTW, lfFaceName)) ? 1 : -1];

typedef struct GdiFontCatalog
{
    MMStringTable *table;
    MMStringOps collation;
    int failed;
} GdiFontCatalog;

static int compare_native(void *context, const void *left, size_t left_count,
                          const void *right, size_t right_count, int ignore_case)
{
    const unsigned *unit = context;
    return mm_native_text_compare(left, left_count, right, right_count, *unit == 2, ignore_case);
}

static int compare_names(void *context, const void *left, MMU32 left_count, const void *right, MMU32 right_count)
{
    const MMStringOps *collation = context;
    const MMU32 order = mm_string_user_compare(collation, left, left_count, right, right_count, 0);
    return order == MM_STRING_LESS ? -1 : order == MM_STRING_GREATER ? 1 : 0;
}

static MMU32 name_length(const void *name, unsigned unit)
{
    const unsigned char *bytes = name;
    MMU32 length = 0;
    while (length < LF_FACESIZE && (bytes[length * unit] || (unit == 2 && bytes[length * unit + 1])))
        ++length;
    return length;
}

static int insert_font(GdiFontCatalog *catalog, DWORD type, const void *name, const void *attributes)
{
    MMU32 index = catalog->table->count;
    MMU32 length;
    if (catalog->failed)
        return 0;
    if (type != TRUETYPE_FONTTYPE)
        return 1;
    length = name_length(name, catalog->table->unit_bytes);
    /* Preserve the legacy midpoint insertion of collation-equal entries. */
    mm_strings_find(catalog->table, name, length, compare_names, &catalog->collation, &index);
    catalog->failed = !mm_strings_insert(catalog->table, index, name, length, attributes);
    return !catalog->failed;
}

static int CALLBACK report_ansi(const LOGFONTA *font, const TEXTMETRICA *metrics, DWORD type, LPARAM context)
{
    (void)metrics;
    return insert_font((GdiFontCatalog *)context, type, font->lfFaceName, font);
}

static int CALLBACK report_wide(const LOGFONTW *font, const TEXTMETRICW *metrics, DWORD type, LPARAM context)
{
    (void)metrics;
    return insert_font((GdiFontCatalog *)context, type, font->lfFaceName, font);
}

int mm_gdi_build_font_catalog(void *native_dc, MMStringTable *table, MMU32 *system_index)
{
    HDC dc = (HDC)native_dc;
    union { LOGFONTA ansi; LOGFONTW wide; } system;
    HFONT font;
    const void *system_name;
    GdiFontCatalog catalog = {0};
    MMU32 index, length;
    int enumerated;

    if (!dc || !table || !system_index || table->count || table->bytes || table->free_count != -1 ||
        table->stride != sizeof(MMI32) + sizeof(MMGdiFontAttributes) ||
        (table->unit_bytes != 1 && table->unit_bytes != 2))
        return 0;
    font = (HFONT)GetStockObject(SYSTEM_FONT);
    if (!font)
        return 0;
    if (table->unit_bytes == 1)
    {
        if (GetObjectA(font, sizeof(system.ansi), &system.ansi) != sizeof(system.ansi))
            return 0;
        system_name = system.ansi.lfFaceName;
    }
    else
    {
        if (GetObjectW(font, sizeof(system.wide), &system.wide) != sizeof(system.wide))
            return 0;
        system_name = system.wide.lfFaceName;
    }
    length = name_length(system_name, table->unit_bytes);
    if (!mm_strings_add(table, system_name, length, &system, NULL))
        return 0;

    catalog.table = table;
    catalog.collation.unit = table->unit_bytes;
    catalog.collation.signed_units = table->unit_bytes == 1 && (char)-1 < 0;
    catalog.collation.context = &catalog.collation.unit;
    catalog.collation.compare = compare_native;
    if (table->unit_bytes == 1)
        enumerated = EnumFontsA(dc, NULL, report_ansi, (LPARAM)&catalog);
    else
        enumerated = EnumFontsW(dc, NULL, report_wide, (LPARAM)&catalog);
    if (!enumerated || catalog.failed || !mm_strings_find(table, system_name, length, compare_names,
                                                          &catalog.collation, &index))
        return 0;
    *system_index = index;
    return 1;
}

int mm_gdi_font_fixed_pitch(const MMGdiFontAttributes *attributes)
{
    return (attributes->bytes[offsetof(LOGFONTA, lfPitchAndFamily)] & 0x03) == FIXED_PITCH;
}
