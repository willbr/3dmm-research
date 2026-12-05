/* FreeType binding moved from Kauai font_freetype.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/freetype_face.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include FT_TRUETYPE_TABLES_H
#include FT_SFNT_NAMES_H
#include FT_WINFONTS_H
#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct MMFreeTypeFace
{
    MMFontFace provider;
    const MMTextHost *text_host;
    FT_Library library;
    FT_Face face;
    void *bytes_owner;
    void (*release_bytes)(void *);
    MMFontCellMetrics cell;
    MMI32 scale, overstrike;
    int monochrome, byte_charmap, embolden, oblique, slant_bitmap, underline;
};

static void close_provider(void *context)
{
    mm_freetype_close(context);
}

static int measure_provider(void *context, MMFontText text, MMFontFaceMetrics *metrics)
{
    MMFreeTypeFace *face = context;
    return mm_freetype_measure(face, face->text_host, &text, metrics);
}

static int rasterize_provider(void *context, MMFontText text, int opaque, MMFontMaskBuffer *out)
{
    MMFreeTypeFace *face = context;
    return mm_freetype_rasterize_owned(face, face->text_host, &text, opaque, face->underline, out);
}

MMFontFace *mm_freetype_bind_face(MMFreeTypeFace *face, const MMTextHost *text_host, int underline)
{
    static const MMFontFaceOps ops = {close_provider, measure_provider, rasterize_provider, NULL};
    if (!face)
        return NULL;
    face->provider.context = face;
    face->provider.ops = &ops;
    face->text_host = text_host;
    face->underline = underline;
    return &face->provider;
}

static MMI32 strike_height(const void *sizes, size_t index)
{
    const FT_Bitmap_Size *strikes = sizes;
    return strikes[index].height;
}

static int set_size(FT_Face face, MMI32 pixels)
{
    size_t count, selected;
    if (FT_IS_SCALABLE(face))
        return FT_Set_Pixel_Sizes(face, 0, (FT_UInt)pixels) == 0;
    if (face->num_fixed_sizes < 1)
        return 0;
    count = (size_t)face->num_fixed_sizes;
    selected = mm_font_bitmap_strike(pixels, count, face->available_sizes, strike_height);
    return selected != count && FT_Select_Size(face, (FT_Int)selected) == 0;
}

static int read_vdmx(FT_Face face, MMFontOutlineMetrics *outline)
{
    const FT_ULong tag = FT_MAKE_TAG('V', 'D', 'M', 'X');
    FT_ULong size = 0;
    size_t capacity;
    unsigned char *bytes;
    if (FT_Load_Sfnt_Table(face, tag, 0, NULL, &size) || size < 6)
        return 1;
    capacity = (size_t)size;
    if ((FT_ULong)capacity != size)
        return 0;
    bytes = calloc(capacity, 1);
    if (!bytes)
        return 0;
    if (FT_Load_Sfnt_Table(face, tag, 0, bytes, &size))
        free(bytes);
    else
    {
        outline->vdmx = bytes;
        outline->vdmx_size = capacity;
    }
    return 1;
}

static int read_cell(MMFreeTypeFace *owned, const MMFreeTypeRequest *request)
{
    FT_Face face = owned->face;
    const FT_Size_Metrics *native = &face->size->metrics;
    const int scalable = FT_IS_SCALABLE(face);
    MMFontMetricInput input = {0};
    MMFontOutlineMetrics outline = {0};
    MMFontCellMetrics winfnt;
    FT_WinFNT_HeaderRec header;
    const TT_OS2 *os2;
    const TT_HoriHeader *hhea;
    int ok;
    input.ascender = native->ascender;
    input.descender = native->descender;
    input.height = native->height;
    input.bitmap_scale = owned->scale;
    input.override_cell = request->cell_override;
    if (!input.override_cell && request->legacy_cell)
    {
        if (scalable)
        {
            os2 = FT_Get_Sfnt_Table(face, ft_sfnt_os2);
            hhea = FT_Get_Sfnt_Table(face, ft_sfnt_hhea);
            if (os2 && hhea && face->units_per_EM && os2->version != 0xffff && (os2->usWinAscent || os2->usWinDescent))
            {
                outline.pixels = (unsigned short)request->pixels;
                outline.units_per_em = face->units_per_EM;
                outline.win_ascent = os2->usWinAscent;
                outline.win_descent = os2->usWinDescent;
                outline.ascender = hhea->Ascender;
                outline.descender = hhea->Descender;
                outline.line_gap = hhea->Line_Gap;
                if (!read_vdmx(face, &outline))
                    return 0;
                input.outline = &outline;
            }
        }
        else if (!FT_Get_WinFNT_Header(face, &header))
        {
            winfnt.ascent = header.ascent;
            winfnt.cell_height = header.pixel_height;
            winfnt.leading = header.external_leading;
            input.winfnt = &winfnt;
        }
    }
    ok = mm_font_cell_metrics(&input, &owned->cell);
    free((void *)outline.vdmx);
    return ok;
}

void mm_freetype_close(MMFreeTypeFace *owned)
{
    if (owned)
    {
        if (owned->face)
            FT_Done_Face(owned->face);
        if (owned->library)
            FT_Done_FreeType(owned->library);
        if (owned->release_bytes)
            owned->release_bytes(owned->bytes_owner);
        free(owned);
    }
}

MMFreeTypeFace *mm_freetype_open(const unsigned char *bytes, size_t size, const MMFreeTypeRequest *request)
{
    MMFreeTypeFace *owned;
    FT_Face face;
    int bold, italic, scalable;
    if (!request || !bytes || !size || size > LONG_MAX || request->pixels < 1 || request->pixels > 32767 ||
        request->face_index < 0 || request->bitmap_scale < 1 || request->bitmap_scale > 32767)
        return NULL;
    owned = calloc(1, sizeof(*owned));
    if (!owned)
        return NULL;
    if (FT_Init_FreeType(&owned->library) ||
        FT_New_Memory_Face(owned->library, bytes, (FT_Long)size, request->face_index, &owned->face) ||
        !set_size(owned->face, request->pixels))
        goto fail;
    face = owned->face;
    if (FT_Select_Charmap(face, FT_ENCODING_UNICODE) && !face->charmap && face->num_charmaps > 0 &&
        FT_Set_Charmap(face, face->charmaps[0]))
        goto fail;
    scalable = FT_IS_SCALABLE(face);
    bold = request->bold && !(face->style_flags & FT_STYLE_FLAG_BOLD);
    italic = request->italic && !(face->style_flags & FT_STYLE_FLAG_ITALIC);
    owned->scale = scalable ? 1 : request->bitmap_scale;
    owned->monochrome = request->monochrome;
    owned->overstrike = bold && (request->legacy_cell || request->cell_override) ? owned->scale : 0;
    owned->embolden = bold && !owned->overstrike;
    owned->oblique = italic;
    owned->slant_bitmap = italic && !scalable;
    owned->byte_charmap = face->charmap && face->charmap->encoding == FT_ENCODING_NONE;
    if (read_cell(owned, request))
        return owned;
fail:
    mm_freetype_close(owned);
    return NULL;
}

MMFreeTypeFace *mm_freetype_open_owned(MMFreeTypeData *data, const MMFreeTypeRequest *request)
{
    MMFreeTypeData storage, empty = {0};
    MMFreeTypeFace *face;
    if (!data || !data->release)
        return NULL;
    storage = *data;
    *data = empty;
    face = mm_freetype_open(storage.bytes, storage.size, request);
    if (face)
    {
        face->bytes_owner = storage.owner;
        face->release_bytes = storage.release;
    }
    else
        storage.release(storage.owner);
    return face;
}

MMFreeTypeFace *mm_freetype_open_bytes(MMFontBytes *bytes, const MMFreeTypeRequest *request)
{
    MMFreeTypeData data;
    data.bytes = bytes->data;
    data.size = bytes->size;
    data.owner = bytes->data;
    data.release = free;
    bytes->data = NULL;
    bytes->size = 0;
    return mm_freetype_open_owned(&data, request);
}

MMFreeTypeFace *mm_freetype_open_source(const MMFontSource *source, const MMFreeTypeRequest *request)
{
    MMFontBytes bytes = {0};
    MMFreeTypeRequest selected;
    if (!source || !request || !mm_font_source_read(source, &bytes))
        return NULL;
    selected = *request;
    selected.face_index = source->info.face_index;
    return mm_freetype_open_bytes(&bytes, &selected);
}

MMFreeTypeFace *mm_freetype_open_legacy_source(const MMFontSource *source, MMI32 pixels, int bold, int italic)
{
    MMFreeTypeRequest request = {0};
    request.pixels = pixels;
    request.bitmap_scale = 1;
    request.bold = bold;
    request.italic = italic;
    request.monochrome = request.legacy_cell = 1;
    return mm_freetype_open_source(source, &request);
}

void mm_freetype_begin_run(const MMFreeTypeFace *face, MMFreeTypeRun *run)
{
    run->cell = face->cell;
    run->layout.pen = 0;
    run->layout.ascent = face->cell.ascent;
    run->layout.scale = face->scale;
    run->layout.legacy_bold = face->overstrike != 0;
    run->byte_charmap = face->byte_charmap;
}

static int load_glyph(MMFreeTypeFace *owned, MMU32 character, int render)
{
    FT_Face face = owned->face;
    const FT_Int32 flags = owned->monochrome ? FT_LOAD_TARGET_MONO : FT_LOAD_TARGET_NORMAL;
    if (face->charmap && face->charmap->encoding == FT_ENCODING_MS_SYMBOL && character < 256 &&
        FT_Get_Char_Index(face, character + 0xf000))
        character += 0xf000;
    if (FT_Load_Char(face, character, flags))
        return 0;
    if (owned->embolden)
        FT_GlyphSlot_Embolden(face->glyph);
    if (owned->oblique && face->glyph->format == FT_GLYPH_FORMAT_OUTLINE)
        FT_GlyphSlot_Oblique(face->glyph);
    return !render || face->glyph->format == FT_GLYPH_FORMAT_BITMAP ||
           !FT_Render_Glyph(face->glyph, owned->monochrome ? FT_RENDER_MODE_MONO : FT_RENDER_MODE_NORMAL);
}

int mm_freetype_glyph(MMFreeTypeFace *owned, MMU32 character, MMGlyphLayout *layout,
                      MMGlyphPosition *position, MMGlyphMask *mask)
{
    FT_GlyphSlot slot;
    MMGlyphLayout next = *layout;
    MMGlyphPosition placed;
    MMGlyphBitmap bitmap;
    if ((position == NULL) != (mask == NULL) || !load_glyph(owned, character, mask != NULL))
        return 0;
    slot = owned->face->glyph;
    if (!mm_glyph_layout_step(&next, slot->advance.x, slot->bitmap_left, slot->bitmap_top, mask ? &placed : NULL))
        return 0;
    if (mask)
    {
        bitmap.pixels = slot->bitmap.buffer;
        bitmap.width = slot->bitmap.width;
        bitmap.rows = slot->bitmap.rows;
        bitmap.pitch = slot->bitmap.pitch;
        bitmap.mode = slot->bitmap.pixel_mode == FT_PIXEL_MODE_MONO ? MM_GLYPH_BITMAP_MONO :
                      slot->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY ? MM_GLYPH_BITMAP_GRAY : 0;
        bitmap.grays = slot->bitmap.num_grays;
        if (!mm_glyph_bitmap_prepare(&bitmap, owned->scale, owned->slant_bitmap, owned->overstrike, mask))
            return 0;
        *position = placed;
    }
    *layout = next;
    return 1;
}

static int name_record(void *context, size_t index, MMFontNameRecord *record)
{
    FT_SfntName name;
    if (FT_Get_Sfnt_Name(context, (FT_UInt)index, &name))
        return 0;
    record->platform = name.platform_id;
    record->encoding = name.encoding_id;
    record->language = name.language_id;
    record->name = name.name_id;
    record->bytes = name.string;
    record->length = name.string_len;
    return 1;
}

typedef struct FaceName
{
    char *bytes;
    size_t length, capacity;
} FaceName;

static int append_name(void *context, const char *bytes, size_t count)
{
    FaceName *name = context;
    size_t needed, capacity;
    char *storage;
    if (count >= (size_t)-1 - name->length)
        return 0;
    needed = name->length + count + 1;
    if (needed > name->capacity)
    {
        capacity = name->capacity <= (size_t)-1 / 2 ? name->capacity * 2 : needed;
        if (capacity < needed)
            capacity = needed;
        storage = realloc(name->bytes, capacity);
        if (!storage)
            return 0;
        name->bytes = storage;
        name->capacity = capacity;
    }
    memcpy(name->bytes + name->length, bytes, count);
    name->length += count;
    name->bytes[name->length] = '\0';
    return 1;
}

static int face_info(FT_Face face, MMI32 index, FaceName *family, MMFontSourceInfo *info)
{
    MMFontFaceNames names = {0};
    FT_WinFNT_HeaderRec header;
    names.context = face;
    names.count = FT_Get_Sfnt_Name_Count(face);
    names.read = name_record;
    names.fallback = face->family_name;
    family->length = 0;
    if (!mm_font_legacy_family(&names, family, append_name))
        return 0;
    info->face.family = family->bytes;
    info->face.family_length = family->length;
    info->face.bitmap_pixels = 0;
    info->face.bold = (face->style_flags & FT_STYLE_FLAG_BOLD) != 0;
    info->face.italic = (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
    info->face_index = index;
    info->fixed_pitch = FT_IS_FIXED_WIDTH(face);
    if (!FT_IS_SCALABLE(face))
    {
        if (!FT_Get_WinFNT_Header(face, &header))
            info->face.bitmap_pixels = (MMI32)header.pixel_height - header.internal_leading;
        else if (face->num_fixed_sizes > 0)
            info->face.bitmap_pixels = face->available_sizes[0].height;
    }
    return 1;
}

int mm_freetype_inspect(const unsigned char *bytes, size_t size, int (*report)(void *, const MMFontSourceInfo *),
                         void *context)
{
    FT_Library library;
    FT_Face face;
    FT_Long count, index;
    MMFontSourceInfo info;
    FaceName family = {0};
    int found = 0, ok;
    if (!bytes || !size || size > LONG_MAX || FT_Init_FreeType(&library))
        return 0;
    if (FT_New_Memory_Face(library, bytes, (FT_Long)size, -1, &face))
        goto done;
    count = face->num_faces;
    FT_Done_Face(face);
    if (count < 1 || count > 2147483647L)
        goto done;
    for (index = 0; index < count; ++index)
    {
        if (FT_New_Memory_Face(library, bytes, (FT_Long)size, index, &face))
        {
            found = 0;
            break;
        }
        ok = face_info(face, (MMI32)index, &family, &info);
        FT_Done_Face(face);
        if (!ok || (family.length && !report(context, &info)))
        {
            found = 0;
            break;
        }
        if (family.length)
            found = 1;
    }
done:
    free(family.bytes);
    FT_Done_FreeType(library);
    return found;
}
